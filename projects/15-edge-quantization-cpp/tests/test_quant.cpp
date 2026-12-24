#include <iostream>

#include "../src/model.hpp"

static int failures = 0;

static void check(bool ok, const char* what, double got) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << ": " << got << "\n";
    failures += !ok;
}

int main() {
    std::mt19937 rng(1);

    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    quant::Vec even(200000);
    for (float& v : even) v = uniform(rng);
    check(quant::calibrate_kl(even) > 0.9f, "KL keeps the range of evenly spread values", quant::calibrate_kl(even));

    std::normal_distribution<float> gauss(0.0f, 1.0f);
    quant::Vec outlier(200000);
    for (float& v : outlier) v = gauss(rng);
    outlier[0] = 100.0f;
    const float clip = quant::calibrate_kl(outlier);
    check(clip > 2.0f && clip < 20.0f, "KL cuts one far outlier, but not the values", clip);

    const int classes = 8;
    const model::Data train = model::make_data(4000, 128, classes, 1.5f, 1);
    const model::Data test = model::make_data(4000, 128, classes, 1.5f, 2);
    const quant::Matrix w = model::train(train, classes);
    const quant::Matrix expected = quant::linear(test.x, w);
    const double fp32 = model::accuracy(expected, test.y);
    check(fp32 > 0.7, "the classifier has learned (chance is 0.125)", fp32);

    const auto ptq8 = quant::run_int8(test.x, quant::quantize_ptq(w, train.x, 8));
    check(model::accuracy(ptq8, test.y) > fp32 - 0.02, "PTQ int8 keeps the accuracy", model::accuracy(ptq8, test.y));

    const auto awq8 = quant::run_int8(test.x, quant::quantize_awq(w, train.x, 8));
    check(quant::relative_error(awq8, expected) < 0.05, "AWQ gives the logits of the float model",
          quant::relative_error(awq8, expected));

    const double ptq4 = quant::relative_error(quant::run_int8(test.x, quant::quantize_ptq(w, train.x, 4)), expected);
    const double awq4 = quant::relative_error(quant::run_int8(test.x, quant::quantize_awq(w, train.x, 4)), expected);
    std::cout << "      relative error of the logits with 4 bits: PTQ " << ptq4 << ", AWQ " << awq4 << "\n";
    check(awq4 < 0.7 * ptq4, "AWQ helps with 4 bits and uneven channels", awq4 / ptq4);

    return failures ? 1 : 0;
}
