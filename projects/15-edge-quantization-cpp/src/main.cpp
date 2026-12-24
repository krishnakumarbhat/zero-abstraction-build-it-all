#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

#include "model.hpp"

struct Args {
    int samples = 8000;
    int features = 256;
    int classes = 8;
    int iters = 200;
    int seed = 42;
    float noise = 2.0f;
    std::string report = "QUANT_REPORT.md";
};

static Args parse_args(int argc, char** argv) {
    Args args;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string key = argv[i];
        const std::string value = argv[i + 1];
        if (key == "--samples") args.samples = std::stoi(value);
        else if (key == "--features") args.features = std::stoi(value);
        else if (key == "--classes") args.classes = std::stoi(value);
        else if (key == "--iters") args.iters = std::stoi(value);
        else if (key == "--seed") args.seed = std::stoi(value);
        else if (key == "--noise") args.noise = std::stof(value);
        else if (key == "--report") args.report = value;
        else throw std::invalid_argument("unknown option " + key);
    }
    return args;
}

// Fastest of several runs, in milliseconds. Other programs can only make a run slower.
template <typename Fn>
static double time_ms(Fn&& fn, int iters) {
    std::vector<double> runs(std::max(1, iters));
    for (double& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        fn();
        run = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    return *std::min_element(runs.begin(), runs.end());
}

int main(int argc, char** argv) {
    const Args args = parse_args(argc, argv);
    const model::Data train = model::make_data(args.samples, args.features, args.classes, args.noise, args.seed);
    const model::Data test = model::make_data(args.samples, args.features, args.classes, args.noise, args.seed + 1);
    const quant::Matrix w = model::train(train, args.classes);
    const quant::Matrix expected = quant::linear(test.x, w);
    const size_t weights = w.v.size();

    volatile float sink = 0.0f;  // keeps the compiler from removing the timed work
    const double fp32_ms = time_ms([&] { sink = quant::linear(test.x, w).v[0]; }, args.iters);

    std::ostringstream table;
    table << std::fixed;
    table << "| Scheme | Test accuracy | Error of the logits | Weights (bytes) | Rounding inputs (ms) | Multiply (ms) |\n";
    table << "|---|---:|---:|---:|---:|---:|\n";
    table << "| FP32 | " << std::setprecision(4) << model::accuracy(expected, test.y) << " | 0 | " << weights * 4
          << " | - | " << std::setprecision(3) << fp32_ms << " |\n";

    const auto add_row = [&](const std::string& name, const quant::QuantizedLinear& layer, int bits) {
        const std::vector<int8_t> codes = quant::quantize_input(test.x, layer);
        const quant::Matrix logits = quant::linear_int8(codes, test.x.rows, layer);
        const double round_ms = time_ms([&] { sink = quant::quantize_input(test.x, layer)[0]; }, args.iters);
        const double multiply_ms =
            time_ms([&] { sink = quant::linear_int8(codes, test.x.rows, layer).v[0]; }, args.iters);
        table << "| " << name << " | " << std::setprecision(4) << model::accuracy(logits, test.y) << " | "
              << quant::relative_error(logits, expected) << " | " << weights * bits / 8 << " | "
              << std::setprecision(3) << round_ms << " | " << multiply_ms << " |\n";
    };
    for (const int bits : {8, 4, 3}) {
        add_row("PTQ int" + std::to_string(bits), quant::quantize_ptq(w, train.x, bits), bits);
        add_row("AWQ int" + std::to_string(bits), quant::quantize_awq(w, train.x, bits), bits);
    }

    std::ostringstream report;
    report << "# Quantization report\n\n"
           << "Written by `quant_engine`. Samples: " << args.samples << " for training and calibration, "
           << args.samples << " others for the test. Features: " << args.features << ", classes: " << args.classes
           << " (chance is " << std::fixed << std::setprecision(3) << 1.0 / args.classes << "), noise: "
           << std::setprecision(1) << args.noise << ", seed: " << args.seed << ". Times are the fastest of " << args.iters
           << " runs on one thread.\n\n"
           << table.str()
           << "\nWeights with 3 and 4 bits are calculated in int8, so their time is the one of int8. "
              "The bytes are the size after packing.\n";
    std::cout << report.str();
    std::ofstream(args.report) << report.str();
    return 0;
}
