# Quantization report

Written by `quant_engine`. Samples: 8000 for training and calibration, 8000 others for the test. Features: 256, classes: 8 (chance is 0.125), noise: 2.0, seed: 42. Times are the fastest of 200 runs on one thread.

| Scheme | Test accuracy | Error of the logits | Weights (bytes) | Rounding inputs (ms) | Multiply (ms) |
|---|---:|---:|---:|---:|---:|
| FP32 | 0.8746 | 0 | 8192 | - | 2.536 |
| PTQ int8 | 0.8710 | 0.0966 | 2048 | 3.381 | 2.390 |
| AWQ int8 | 0.8738 | 0.0093 | 2048 | 3.288 | 2.473 |
| PTQ int4 | 0.8359 | 0.2964 | 1024 | 3.470 | 2.540 |
| AWQ int4 | 0.8701 | 0.0972 | 1024 | 3.568 | 2.941 |
| PTQ int3 | 0.7994 | 0.3691 | 768 | 3.880 | 2.688 |
| AWQ int3 | 0.8386 | 0.2449 | 768 | 5.667 | 4.586 |

Weights with 3 and 4 bits are calculated in int8, so their time is the one of int8. The bytes are the size after packing.
