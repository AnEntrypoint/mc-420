# Faust references and the pitch engine

- `chain.dsp` — the reference chain: pitch → delay → reverb → microrepeat → filters.
- `filters.dsp`, `delay.dsp`, `reverb.dsp`, `microrepeat.dsp`, `multitranspose.dsp` — its stages. The shipped
  stages are C++ (`src/dsp/pre_stage.h`, `post_stage.h`); `test/pre-stage-parity` and
  `test/post-parity` compare them with these files.
- `soladSnacOctaver.h`, `snacPeriodTracker.h`, `grainFormant.h`, `vowelFormant.h` — the pitch
  engine, used by the C++ stage and, through `pitch_ffi.h` and `pitch_poly_ffi.h`, by the
  Faust reference.
