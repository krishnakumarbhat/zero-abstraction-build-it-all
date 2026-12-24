# Edge quantization in C++

Quantizes a small classifier to 8, 4 and 3 bits and measures what that costs. No dependencies, one thread.

| Scheme | Test accuracy | Error of the logits | Weights (bytes) |
|---|---:|---:|---:|
| FP32 | 0.875 | 0 | 8192 |
| PTQ int8 | 0.871 | 0.097 | 2048 |
| AWQ int8 | 0.874 | 0.009 | 2048 |
| PTQ int4 | 0.836 | 0.296 | 1024 |
| AWQ int4 | 0.870 | 0.097 | 1024 |
| PTQ int3 | 0.799 | 0.369 | 768 |
| AWQ int3 | 0.839 | 0.245 | 768 |

Chance is 0.125. The numbers come from 8,000 test samples that were not used for training or calibration. The order is the same for the five other seeds I tried. The full table with times is in [QUANT_REPORT.md](QUANT_REPORT.md).

**What I learned:**

- With 4 bits, AWQ keeps nearly the whole accuracy and PTQ loses 4 points. The data has a few channels that are 20 times larger than the others. Their weights are small, so plain rounding destroys them first, although they matter as much as the rest.
- int8 is not faster here. The multiplication is about as fast as FP32 with SIMD, and rounding the inputs comes on top. For a single small layer, the gain is memory, not time.

## How it works

1. **Data and training** (`src/model.hpp`): synthetic data with 8 classes, softmax regression with gradient descent.
2. **Weights** (`quantize_weights`): `q = round(w / scale)`, one scale for each output.
3. **Inputs** (`calibrate_kl`): find the clip whose rounded distribution is closest to the original one (KL divergence).
4. **AWQ** (`quantize_awq`): multiply the weights of important channels before rounding and divide the inputs by the same number. The strength is searched on the calibration data.
5. **Inference** (`linear_int8`): int8 inputs times int8 weights, summed in int32.

## Build, test, run

```bash
cd projects/15-edge-quantization-cpp
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/quant_engine
```

Options: `--samples`, `--features`, `--classes`, `--noise`, `--seed`, `--iters`, `--report`.

## Mistakes in the first version

The first version reported an accuracy of 0.026. The causes are worth remembering:

- The weights were random. Nothing was trained, so no accuracy had a meaning.
- The KL calibration compared the smallest clip with itself. Its divergence was 0, so it always won and cut off most of the signal.
- AWQ multiplied the weights but did not divide the inputs, so it calculated a different function.

`tests/test_quant.cpp` checks each of these points.

## Limits

One linear layer and synthetic data. Codes with 3 and 4 bits are stored in int8 while running, the table shows their size after packing.
