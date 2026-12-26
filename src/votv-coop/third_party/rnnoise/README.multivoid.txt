# RNNoise, as vendored here

Source: https://github.com/xiph/rnnoise at `70f1d256acd4b34a572f999a05c87bf00b67730d` (after 0.2), BSD-3 (`COPYING`).
Only the files the library needs are here; the training code, the tools and the examples are not.

What differs from upstream:

| File | Change |
|---|---|
| `src/denoise.c` | `rnnoise_model_from_buffer` sets `model->file` to null. Upstream leaves it unset and `rnnoise_model_free` closes it, which crashes. |
| `src/rnnoise_data.c`, `src/rnnoise_data.h` | From upstream's model archive `rnnoise_data-0a8755f8e2d834eff6a54714ecc7d75f9932e845df35f8b59bc52a7cfe6e8b37.tar.gz` (the name is its SHA-256). The `.c` keeps `init_rnnoise` alone; the arrays are `weights.bin`. |
| `weights.bin` | The same arrays, written by upstream's `src/write_weights.c` built with `-DDISABLE_DEBUG_FLOAT -DDUMP_BINARY_WEIGHTS`. SHA-256 `1ad07b428be34c74d9678d05b3c387b73ccf0e6203a1a5f9ce58689b30b303c8`. |
