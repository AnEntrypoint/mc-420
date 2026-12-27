# Fitting a patch by search

`fit.py` turns the dials of the MC-420's synth until a shelf sound stands as near as it can to the SMK-420's own render of the same sound. `near.py` does the same with a patch of the SMK-420 towards given clips. Decision and results: ADR-194.

## What comes from DawDreamer

[DawDreamer](https://github.com/dbraun/DawDreamer) shows three ways to better a patch:

| its example | what it does | here |
|---|---|---|
| `multiprocessing_plugins` | many patches rendered side by side, each worker keeps one engine alive and takes the next patch from a queue | taken over: `patch_bench --serve` stays up in each worker and answers one patch after another |
| `Faust_to_QDax` | evolution search that needs only a score for each patch | taken over as CMA-ES, written here in numpy (`search.py`) |
| `Faust_to_JAX` | a Faust program becomes a function with a gradient, and its dials are learned | left out: it needs the synth in Faust, and neither of ours is |

DawDreamer plays Faust programs and VST plug-ins. The synth of the MC-420 is aloop's own build of Surge and the one of the SMK-420 is its firmware in C, so neither can be hosted in it, and a stand-in would be fitted instead of the instrument. Only the way of working is taken over. No code of it is copied, and nothing here calls it: it is GPL-3.0 and this repository is MIT. It stays what it was, a reference outside CI (`test/host-tests/dawdreamer.sh`).

## How a sound is fitted

1. The SMK-420's engine plays the sound twice: four notes to search with and three or four that the search never sees, the lowest, the highest, a longer one and, for stabs and pads, a chord.
2. The search starts from the patch that `tools/shelf-bank/build.py` makes. It first tries a few oscillator models and filters, then turns all dials that can be heard at once, within their ends and from a fixed seed.
3. `sound.py` says how far two notes are apart, in dB: the spectrum in bands at three window lengths, the envelope, the colour and the movement. The sound may be louder or softer as a whole, one gain for all notes, because `level.py` sets that afterwards.
4. A fit is kept when the unseen notes come nearer by at least 0.4 dB and 12 percent, none of them goes clearly the other way, the distance that the SMK-420's own bench measures does not grow, LEVEL can still bring the sound to -16 dBFS, and eight equal notes stay as even in level as they were, or within 0.5 dB. Two oscillators that begin each note at another place against each other can sound right once and be 2 dB softer the next time.

The two takes of the SMK-420 are also held against each other. That number is the floor: nearer than that means nothing.

**A smaller distance is not a pass.** It says that the numbers of the spectrum and the envelope agree better, not that the sound is good, and not that it is the same sound to an ear. The passes of the shelf were given on the SMK-420 by a judge and by ear, and a fitted sound on the MC-420 has neither until somebody has listened. The A/B clips are for that.

## Run it

In Actions: the workflow `patch-fit`, with `sounds` (names with commas between, or empty for all), `minutes` for each sound and `machines`. The first job turns the dials of the synth's own patches at random and has to find them again; if it cannot, nothing is fitted. Each machine leaves its fits and the clips (SMK-420, before, after) in `patch-fit-N`, and prints every fit in its log.

    python3 tools/patch-fit/keep.py fits.json...
    python3 tools/shelf-bank/build.py SMK-420 src/dsp/shelf_sounds.h
    python3 tools/shelf-bank/level.py SMK-420 build

`keep.py` writes `tools/shelf-bank/fits.json`, and also reads the log of a run in place of the json. A fit holds the mark of the SMK-420 patch it was made for: when that patch changes, `build.py` leaves the fit out, says so, and takes the plain conversion until the sound is fitted again.

`--across` (the workflow input `across`) starts from the fit that is kept and adds notes spread over the sound's range. The search pays for each dB beyond 2.5 by which its level from key to key leaves the SMK-420's, and such a fit lands only when that is at most 4 dB and at least 1 dB better than before and the unseen notes are no farther away. `--tries` runs that many searches for each sound, each from another seed.

## A patch of the SMK-420 towards a clip

`near.py` begins with a patch of a family file, moves its continuous numbers within what the 64 sounds use, and renders each try with the SMK-420's engine. It runs in that repository's workflow `patch bench`, because nothing is rendered there on the owner's computer:

    python3 away.py send NAME MC-420/tools/patch-fit +near.py +smk.py +search.py +sound.py +wanted.json +a.flac 'python3 near.py psy "OFF BEAT" wanted.json --minutes 20'

`wanted.json` lists clips of single notes, `[{"file": "a.flac", "note": 45, "strength": 100, "hold": 0.4}]`. A job takes about 45 kB, so a clip is a short mono flac (that bench drops wav and mp3 files on the way in). `MODULE:SOUND` in place of the file takes another patch as the target, which shows how far the search gets where the answer is known. In twelve minutes on one machine BUNGEE moved towards OFF BEAT from 10.1 to 3.2 dB on notes the search had not seen, and LAST CHORD towards STRUCK from 19.1 to 6.1 (run 51770386249). It writes the patch, the changed numbers and three clips to `$OUT`. What it finds is a draft: the bar in the SMK-420's `instrument/listen/patch/AGENTS.md` and the judge come after it. Clips of records stay out of both repositories.

## The catalog sounds

`even.py` brings the sounds of `src/dsp/catalog_sounds.h` to -16 dBFS in their loudest fifth, like the shelf. LEVEL does it alone where it can. Where a sound is more than 5.5 dB beyond its reach, the search turns only dials that the sound already places, and is held to the sound's own render: it must get louder and stay near its own spectrum, envelope and movement. In Actions: `patch-fit` with `catalog` on. The machines print `EVEN` lines; `python3 tools/patch-fit/even.py <those lines> --keep` writes them into the file.

On 2026-12-26 (run 51947591517) nine sounds needed more than LEVEL: MODAL PLK, COMB PLUCK, HERTZ GRAN, CLOUD GRAN, RUBBERY SQ, BASS SQLCH, CRUSH FORM, LOOP PERC, 3LANE KICK. The other eighteen only had LEVEL set. Nobody has listened to them yet.

Catalog levels are set from what `synth_patch_sound levels` prints, which judges a settled strike with every voice, as it does for the shelf. The per-sound lines of the full check are a strike right after the sound is called up and can read 4 dB apart from that, so they are no level to trim to.
