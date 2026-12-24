// Synthetic data and a small softmax classifier, so that the accuracy has a meaning.
#pragma once

#include <random>

#include "quant.hpp"

namespace model {

struct Data {
    quant::Matrix x;
    std::vector<int> y;
};

// Every class raises its own block of features. The channels have very different sizes, as in real
// networks: every eighth feature is 20 times larger. All sets with the same seed share these sizes.
inline Data make_data(int samples, int features, int classes, float noise, int seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> gauss(0.0f, noise);
    Data data{quant::Matrix(samples, features), std::vector<int>(samples)};
    const int block = std::max(1, features / classes);
    for (int i = 0; i < samples; ++i) {
        const int label = i % classes;
        data.y[i] = label;
        for (int j = 0; j < features; ++j) {
            const float signal = j / block == label ? 1.0f : 0.0f;
            data.x.row(i)[j] = (signal + gauss(rng)) * (j % 8 == 0 ? 20.0f : 1.0f);
        }
    }
    return data;
}

// Full-batch gradient descent on inputs with standard deviation 1. The standard deviation is moved
// into the weights at the end, so the classifier works on raw inputs.
inline quant::Matrix train(const Data& data, int classes, int epochs = 150, float rate = 0.5f) {
    const int n = data.x.rows;
    const int d = data.x.cols;
    quant::Vec size(d, 0.0f);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < d; ++j) size[j] += data.x.row(i)[j] * data.x.row(i)[j];
    }
    for (float& s : size) s = std::sqrt(std::max(s / static_cast<float>(n), 1e-12f));
    quant::Matrix x = data.x;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < d; ++j) x.row(i)[j] /= size[j];
    }

    quant::Matrix w(classes, d);
    for (int epoch = 0; epoch < epochs; ++epoch) {
        const quant::Matrix logits = quant::linear(x, w);
        quant::Matrix grad(classes, d);
        for (int i = 0; i < n; ++i) {
            const float* z = logits.row(i);
            const float top = *std::max_element(z, z + classes);
            float sum = 0.0f;
            for (int c = 0; c < classes; ++c) sum += std::exp(z[c] - top);
            for (int c = 0; c < classes; ++c) {
                const float push = std::exp(z[c] - top) / sum - (c == data.y[i] ? 1.0f : 0.0f);
                for (int j = 0; j < d; ++j) grad.row(c)[j] += push * x.row(i)[j];
            }
        }
        for (size_t i = 0; i < w.v.size(); ++i) w.v[i] -= rate / static_cast<float>(n) * grad.v[i];
    }
    for (int c = 0; c < classes; ++c) {
        for (int j = 0; j < d; ++j) w.row(c)[j] /= size[j];
    }
    return w;
}

inline double accuracy(const quant::Matrix& logits, const std::vector<int>& y) {
    int right = 0;
    for (int i = 0; i < logits.rows; ++i) {
        const float* z = logits.row(i);
        right += std::max_element(z, z + logits.cols) - z == y[i];
    }
    return static_cast<double>(right) / logits.rows;
}

}  // namespace model
