// Quantization of one linear layer: calibration, PTQ and AWQ.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace quant {

using Vec = std::vector<float>;

struct Matrix {
    int rows = 0;
    int cols = 0;
    Vec v;

    Matrix() = default;
    Matrix(int r, int c) : rows(r), cols(c), v(static_cast<size_t>(r) * c, 0.0f) {}
    float* row(int r) { return v.data() + static_cast<size_t>(r) * cols; }
    const float* row(int r) const { return v.data() + static_cast<size_t>(r) * cols; }
};

// Weights as whole numbers. Real weight = q * scale[row] / channel[col].
// Codes with fewer than 8 bits are also kept in int8_t; packing them would only save memory.
struct QuantizedLinear {
    int rows = 0;
    int cols = 0;
    std::vector<int8_t> q;
    Vec scale;
    Vec channel;
    float input_scale = 1.0f;
};

inline int max_code(int bits) { return (1 << (bits - 1)) - 1; }

inline Matrix linear(const Matrix& x, const Matrix& w) {
    Matrix out(x.rows, w.rows);
    for (int i = 0; i < x.rows; ++i) {
        for (int r = 0; r < w.rows; ++r) {
            const float* a = x.row(i);
            const float* b = w.row(r);
            float sum = 0.0f;
            // Allows the compiler to reorder the sum, otherwise FP32 runs without SIMD and looks slow.
#pragma omp simd reduction(+ : sum)
            for (int j = 0; j < x.cols; ++j) sum += a[j] * b[j];
            out.row(i)[r] = sum;
        }
    }
    return out;
}

inline float max_abs(const Vec& values) {
    float m = 0.0f;
    for (float v : values) m = std::max(m, std::fabs(v));
    return m;
}

// Find the clip that keeps the distribution of |values| closest to the original after int8
// rounding (KL divergence). P holds the clipped tail in its last bin. Q is built WITHOUT the tail:
// otherwise the smallest candidate is compared with itself, has divergence 0, and always wins.
inline float calibrate_kl(const Vec& values, int bins = 2048, int levels = 128) {
    const float top = max_abs(values);
    if (top <= 0.0f) return 1.0f;

    std::vector<double> hist(bins, 0.0);
    for (float v : values) {
        hist[std::min(bins - 1, static_cast<int>(std::fabs(v) / top * bins))] += 1.0;
    }

    double tail = static_cast<double>(values.size());
    for (int i = 0; i < levels; ++i) tail -= hist[i];

    double best = std::numeric_limits<double>::infinity();
    int best_size = bins;
    for (int size = levels; size <= bins; ++size) {
        const double total = static_cast<double>(values.size());
        const double inside = total - tail;
        double kl = 0.0;
        for (int level = 0; level < levels; ++level) {
            const int first = static_cast<int>(static_cast<int64_t>(level) * size / levels);
            const int last = static_cast<int>(static_cast<int64_t>(level + 1) * size / levels);
            double mass = 0.0;
            int used = 0;
            for (int i = first; i < last; ++i) {
                mass += hist[i];
                used += hist[i] > 0.0;
            }
            for (int i = first; i < last; ++i) {
                const double p = (hist[i] + (i == size - 1 ? tail : 0.0)) / total;
                const double q = hist[i] > 0.0 ? mass / used / inside : 0.0;
                if (p > 0.0) kl += p * std::log(p / std::max(q, 1e-9));
            }
        }
        if (kl < best) {
            best = kl;
            best_size = size;
        }
        if (size < bins) tail -= hist[size];
    }
    return top * static_cast<float>(best_size) / static_cast<float>(bins);
}

inline Vec mean_abs_per_channel(const Matrix& x) {
    Vec mean(x.cols, 0.0f);
    for (int i = 0; i < x.rows; ++i) {
        for (int j = 0; j < x.cols; ++j) mean[j] += std::fabs(x.row(i)[j]);
    }
    for (float& m : mean) m = std::max(m / static_cast<float>(x.rows), 1e-6f);
    return mean;
}

// Round weight * channel. One scale for each output row.
inline QuantizedLinear quantize_weights(const Matrix& w, const Vec& channel, int bits) {
    QuantizedLinear out;
    out.rows = w.rows;
    out.cols = w.cols;
    out.q.resize(w.v.size());
    out.scale.resize(w.rows);
    out.channel = channel;
    const int top = max_code(bits);
    for (int r = 0; r < w.rows; ++r) {
        float biggest = 0.0f;
        for (int j = 0; j < w.cols; ++j) biggest = std::max(biggest, std::fabs(w.row(r)[j] * channel[j]));
        const float scale = std::max(biggest / static_cast<float>(top), 1e-12f);
        out.scale[r] = scale;
        for (int j = 0; j < w.cols; ++j) {
            const int code = static_cast<int>(std::lrint(w.row(r)[j] * channel[j] / scale));
            out.q[static_cast<size_t>(r) * w.cols + j] = static_cast<int8_t>(std::clamp(code, -top, top));
        }
    }
    return out;
}

inline Matrix dequantized(const QuantizedLinear& layer) {
    Matrix w(layer.rows, layer.cols);
    for (int r = 0; r < layer.rows; ++r) {
        for (int j = 0; j < layer.cols; ++j) {
            const int code = layer.q[static_cast<size_t>(r) * layer.cols + j];
            w.row(r)[j] = static_cast<float>(code) * layer.scale[r] / layer.channel[j];
        }
    }
    return w;
}

inline double relative_error(const Matrix& got, const Matrix& expected) {
    double diff = 0.0;
    double size = 0.0;
    for (size_t i = 0; i < got.v.size(); ++i) {
        const double d = static_cast<double>(got.v[i]) - expected.v[i];
        diff += d * d;
        size += static_cast<double>(expected.v[i]) * expected.v[i];
    }
    return std::sqrt(diff / std::max(size, 1e-30));
}

inline void calibrate_input(QuantizedLinear& layer, const Matrix& calibration) {
    Vec scaled(calibration.v.size());
    for (size_t i = 0; i < scaled.size(); ++i) scaled[i] = calibration.v[i] / layer.channel[i % layer.cols];
    layer.input_scale = calibrate_kl(scaled) / 127.0f;
}

inline QuantizedLinear quantize_ptq(const Matrix& w, const Matrix& calibration, int bits) {
    QuantizedLinear layer = quantize_weights(w, Vec(w.cols, 1.0f), bits);
    calibrate_input(layer, calibration);
    return layer;
}

// AWQ: multiply the weights of important channels before rounding and divide the inputs by the same
// number, so the product does not change. The strength is searched on the calibration inputs.
inline QuantizedLinear quantize_awq(const Matrix& w, const Matrix& calibration, int bits) {
    const Vec importance = mean_abs_per_channel(calibration);
    const Matrix expected = linear(calibration, w);
    QuantizedLinear best;
    double best_error = std::numeric_limits<double>::infinity();
    for (int step = 0; step <= 10; ++step) {
        Vec channel(w.cols);
        for (int j = 0; j < w.cols; ++j) channel[j] = std::pow(importance[j], static_cast<float>(step) / 10.0f);
        QuantizedLinear layer = quantize_weights(w, channel, bits);
        const double error = relative_error(linear(calibration, dequantized(layer)), expected);
        if (error < best_error) {
            best_error = error;
            best = std::move(layer);
        }
    }
    calibrate_input(best, calibration);
    return best;
}

inline std::vector<int8_t> quantize_input(const Matrix& x, const QuantizedLinear& layer) {
    std::vector<int8_t> out(x.v.size());
    Vec factor(x.cols);
    for (int j = 0; j < x.cols; ++j) factor[j] = 1.0f / (layer.channel[j] * layer.input_scale);
    for (int i = 0; i < x.rows; ++i) {
        const float* in = x.row(i);
        int8_t* codes = out.data() + static_cast<size_t>(i) * x.cols;
        for (int j = 0; j < x.cols; ++j) {
            const float code = std::clamp(in[j] * factor[j], -127.0f, 127.0f);
            // Adding a half with the sign of the value and cutting is a rounding that vectorizes.
            codes[j] = static_cast<int8_t>(static_cast<int>(code + std::copysign(0.5f, code)));
        }
    }
    return out;
}

inline Matrix linear_int8(const std::vector<int8_t>& x, int rows, const QuantizedLinear& layer) {
    Matrix out(rows, layer.rows);
    for (int i = 0; i < rows; ++i) {
        const int8_t* a = x.data() + static_cast<size_t>(i) * layer.cols;
        for (int r = 0; r < layer.rows; ++r) {
            const int8_t* b = layer.q.data() + static_cast<size_t>(r) * layer.cols;
            int32_t sum = 0;
            for (int j = 0; j < layer.cols; ++j) sum += static_cast<int16_t>(a[j]) * static_cast<int16_t>(b[j]);
            out.row(i)[r] = static_cast<float>(sum) * layer.input_scale * layer.scale[r];
        }
    }
    return out;
}

inline Matrix run_int8(const Matrix& x, const QuantizedLinear& layer) {
    return linear_int8(quantize_input(x, layer), x.rows, layer);
}

}  // namespace quant
