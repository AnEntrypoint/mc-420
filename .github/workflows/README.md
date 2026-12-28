# Workflows

`pipeline.yml` is the one build of the device payload. Every push to `main` or `ci-test/**` (docs, `*.md` and witness records excepted), every pull request and every dispatch runs it, and every payload it ships comes from that one run.

## pipeline.yml

| Job | Runner | Runs when | Output artifacts |
| --- | --- | --- | --- |
| `plan` | `ubuntu-24.04-arm`, no container | always | the content keys and the job plan; cached `aloop-aarch64-musl`, `surge-bench-aarch64-musl`, `aloop-pgo-profile`, `pi-lane-helpers` and shipped bundles re-uploaded on a key hit |
| `aloop` | `ubuntu-24.04-arm`, alpine CI image | the aloop key missed, or `rebuild-aloop` was dispatched | `aloop-aarch64-musl` (aloop, aloop.build), `surge-bench-aarch64-musl`, `aloop-pgo-profile` |
| `lv2` | per bundle | a shipped bundle's key missed | `delayverb-lv2` |
| `lv2-dev` | per bundle, never fails the run | an unshipped bundle's key has no cache | `home-fx-lv2`, `home-fx-lv2-x64`, `pitchtracker-lv2` |
| `image` | `ubuntu-24.04-arm` | not a pull request, not a trial unless its branch is named `ci-test/image…`, and the image key was never released | `aloop-<board>-image`, `-sdcard`, `-netboot-root`, `-root` (pi3, pi4, pi5, pi-zero2; no netboot root or lone prebuilt root for pi-zero2) |
| `image-patch` | `ubuntu-24.04-arm`, never fails the run | every image built, once per row of `tools/netboot/patch-bases.tsv` | `aloop-<board>-netboot-patch-<commit of the older root>` |
| `opi-prime-image` | `ubuntu-24.04-arm` | as `image` | `aloop-opi-prime-image` |
| `proofs` | `ubuntu-24.04-arm` | `main`, after `host-tests` and `portal-instrument`, also when they failed | `proofs`: the proof sheet. `tools/proofs/functions.mjs` takes the functions from the tables and `functions.tsv`; `checks.tsv` names for each the host check that covers it and the check, or `itself:<rule>` for its own line `PASS planted for <rule>`, that shows its fault is caught; `plants.json` adds planted faults by function and check, and `fetch-planted.mjs` takes each result from the newest `planted` run on `main` of the last three days in which the plant, the check and its folders under `test/` and `tools/` were the same as here; every check of a function needs one before it is proven. `pages.yml` puts it on `docs/proofs` with its history. Beside it, apart, stand the nights played on the lab MC-420: `docs/proofs/lab/<night>.jsonl`, one line `{function, verdict, build, at, run, checks}` for each function, `checks` being `[{name, result, fault}]` as in the sheet; without a caught fault in every check a night is "played right", never "proven" (`docs/proofs/lab.mjs`) |
| `release` | `ubuntu-24.04-arm` | `main`, every image built and every check green | `release.yml`: the `latest` release at this run's commit, with aloop.build in its notes |
| `host-tests`, `rig`, `budget` | reusable workflows | `host-tests` at once (it generates its own Faust C++ in the ubuntu image); `rig` after `aloop-aarch64-musl`; `budget` after `surge-bench-aarch64-musl` and `delayverb-lv2` | their own reports |

`tools/ci/plan.cjs keys` hashes the git tree entries of each part's inputs with the CI image tag, so a key changes exactly when an input does. `plan.cjs decide` turns the cache hits into the job outputs above.

aloop is one whole-binary PGO build (`tools/ci/build-aloop.sh`): instrumented, trained by the KO rig jam (`aloop_pgo_train`, `KO_VIRTUAL=1` set by `build-aloop.sh`, with `kernel.randomize_va_space=0` on the runner for the virtual clock), rebuilt from the profile. The profile and the binary are stored under the aloop key; a rebuild of the same key reads the stored profile and fails unless the binary is byte-identical (dispatch with `rebuild-aloop`, or rerun the `aloop` job), printing the ELF sections that differ. Surge stamps its build date and build host into its version string, so `build-aloop.sh` sets `SOURCE_DATE_EPOCH` to the Surge commit time and `tools/ci-image/run.sh` gives every container the same hostname. `tools/ci/provenance.py` writes `aloop.build` beside it: commit, dirty flag, compiler, flag hash, profile hash, binary hash, CI image and run.

ccache is restored by prefix (`ccache-aloop-<CI image>-<flag hash>-`). `main` saves a new entry only when the instrumented pass hit under 90 % or the entry it restored is 6 hours old (`tools/ci/ccache-keep.sh`), then drops every other `ccache-aloop-` entry (`tools/ci/drop-superseded-caches.sh`).

On `main` one pipeline run is in progress and one waits: a newer push replaces the waiting one, so a burst of pushes is checked as one batch and the runner queue stays short. The sound ledger compares with the nearest earlier render and reads the messages of every commit since it.

The image jobs cancel an older run's image job for the same ref and board, so a burst of pushes yields one image. The Pi RT kernel is the boot set `image/fetch-rt-boot.sh pi` pins; the OPi base is the Armbian image `kernel/opi.pin` names with its sha256, downloaded from the mirror release `armbian-opi-prime-<first 12 hex of the sha256>`, checked, and cached by that hash.

## Other build workflows

`build-rt-kernel.yml`, `build-rt-kernel-opi.yml` and `build-opi-armbian-source.yml` build the kernels and the Armbian base. `build-audio-injector.yml`, `build-dsp-cli-aarch64.yml` and `build-link-probe.yml` run only when their own sources change; `build-mcast-sniff.yml` only on dispatch. `pages.yml` publishes the site through `actions/deploy-pages`.

`page.yml` runs only on dispatch, for work on the browser page: it builds the pictures and the panels, runs the portal checks and keeps a preview (simulator, portal, web) of about a megabyte. `gh workflow run page.yml --ref <branch>` checks a branch before it goes to `main`; `-f smk-commit=<full commit>` takes new pictures from the SMK-420.

`patch-fit.yml` runs only on dispatch: it searches the dials of the shelf's synth sounds towards the SMK-420's own renders, on up to four machines, and leaves the fits and A/B clips. Nothing of it lands by itself; `tools/patch-fit/README.md` says how. `gh workflow run patch-fit.yml --ref <branch> -f sounds='OFF BEAT,TALKER' -f minutes=12`.

## LV2 bundles

`tools/faust-pinned/bundles.json` lists every bundle with its class, source, Faust mode and whether the device ships it; `tools/faust-pinned/build-bundle.sh` builds one: `generate` runs Faust (in CI, always in the ubuntu image, whose apt faust 2.70.3 is the one codegen of the repo), `compile` builds the plugin (alpine image for the device bundles). Local equivalent of a CI bundle:

```
sh tools/faust-pinned/build-bundle.sh all delayverb effects/delayverb-src delayverb.dsp faust-scalar out
```

Local runs are for measurement only; the CI artifact is the release build.
