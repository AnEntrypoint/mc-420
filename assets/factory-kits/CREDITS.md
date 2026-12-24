# Factory kit credits

Five factory drum kits for MC-420 (aloop). Each kit fills the 25 drum slots (keys C3 to C5, MIDI 48 to 72) and has one chromatic keys sample
recorded at its root note. Every file is 48 kHz, 16-bit, mono, starts on its transient and ends in a fade.

Licence policy: only sounds made in this repository, CC0 or public-domain recordings, CC BY recordings with the attribution below, or
CC BY-SA recordings, whose derived files then carry CC BY-SA. Nothing non-commercial, no-derivatives, GPL, personal-use-only, or behind an account.
No CC BY-SA recording is used, so every file here is CC0 or CC BY as its sources allow.

## Shared layout

Every kit uses the same keys for the same jobs, so a player can switch kits without relearning the keyboard. The percussive kit maps
world percussion onto the same jobs (for example the cajon bass is the kick and egg shaker the closed hat); its table below names each sound.

| Key | MIDI | Role | Use |
|---|---|---|---|
| C3 | 48 | kick | main kick (the cajon bass tone in the percussive kit) |
| C#3 | 49 | cross-stick | cross-stick, or the kit's click: woodblock or claves |
| D3 | 50 | snare | main backbeat snare (the cajon slap in the percussive kit) |
| D#3 | 51 | snare-2 | second backbeat voice: handclaps, or a stick snare beside a brush kit |
| E3 | 52 | ghost-snare | soft snare stroke for ghost notes |
| F3 | 53 | tom-low | low tom or low hand drum |
| F#3 | 54 | hat-closed | closed hi-hat (egg shaker in the percussive kit) |
| G3 | 55 | tom-mid | mid tom or mid hand drum |
| G#3 | 56 | hat-pedal | hi-hat foot chick or the shortest hat |
| A3 | 57 | tom-high | high tom or high hand drum |
| A#3 | 58 | hat-open | open hi-hat |
| B3 | 59 | kick-2 | second kick: a longer, rounder or deeper bass drum |
| C4 | 60 | crash | crash cymbal (gong in the percussive kit) |
| C#4 | 61 | ride | ride cymbal bow (low agogo in the percussive kit) |
| D4 | 62 | rimshot | rimshot or rim-stroke accent |
| D#4 | 63 | ride-bell | ride bell (high agogo in the percussive kit) |
| E4 | 64 | snare-3 | flam, brush sweep or other alternate snare stroke |
| F4 | 65 | hat-half | half-open hi-hat or a short scrape |
| F#4 | 66 | shaker | shaker or maracas |
| G4 | 67 | perc-1 | percussion: hand drum, conga or tambourine |
| G#4 | 68 | perc-2 | percussion: tuned log drum, tambourine or snap |
| A4 | 69 | perc-3 | percussion: clave, cabasa, triangle or another colour |
| A#4 | 70 | bass-1 | bass note on the kit's root (a tuned hang note in the percussive kit) |
| B4 | 71 | bass-2 | bass note on the fifth |
| C5 | 72 | tonal | one chord voicing or a third tuned note |

Slot gains: kick, snare and bass are levelled to hit hard on their own, so each kit.json gives every slot and the keys sample one gain
that keeps a kick, a snare and a bass note struck together at full velocity below -1.0 dBFS.

## Attribution required

- Wurlitzer EP200 samples from Greg Sullivan's E-Pianos by Greg Sullivan (sfz mapping by kinwie) - https://github.com/sfzinstruments/GregSullivan.E-Pianos - licensed under CC-BY-3.0 (https://creativecommons.org/licenses/by/3.0/). Changes: trimmed to the transient, filtered, repitched or retuned, layered into chords, saturated and level-matched as each slot description says.
  Used in lofi/24-chord-dm9.wav.
- jRhodes3d, samples of a 1977 Rhodes Mark I Stage 73 by Jeffrey Learman - https://github.com/sfzinstruments/jlearman.jRhodes3d - licensed under CC-BY-4.0 (https://creativecommons.org/licenses/by/4.0/). Changes: trimmed to the transient, filtered, repitched or retuned, layered into chords, saturated and level-matched as each slot description says.
  Used in boombap/24-chord-cm9.wav, boombap/keys.wav.

## Made sounds

Sources marked `made` were synthesised here, with no recorded material: the voice models are in tools/factory-kits/synth_voices.py
(drum-machine circuit models, analog bass and pad, psy kick) and each sound's settings are in tools/factory-kits/kit_designs.py.

## Layered kits

The kits in folders named `kit-` and a number (LONG KICK, BREATH, TRIPLETS) were synthesised for this project, with no recorded material.
They have 12 drums, each recorded at three strengths and several times, and no keys sample. Their sound names are in each kit.json.

## Reference recordings

These recordings were listened to and measured to tune made sounds. No audio from them is in any kit file, so their licences do not pass on.

- [808patterns 01.ogg](https://commons.wikimedia.org/wiki/File:808patterns_01.ogg) by Theofanis Siassios, CC BY-SA 3.0 (https://creativecommons.org/licenses/by-sa/3.0/): patterns played on a Roland TR-808; the EDM kick-long was matched to its bass drum's pitch and decay.
- [909 house pattern.ogg](https://commons.wikimedia.org/wiki/File:909_house_pattern.ogg) by Christian Carville, CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/): a house pattern played on a Roland TR-909; the EDM kick, clap, rimshot and hats were matched to its pitch curves, envelopes, spectra and partials.

## EDM (126 BPM, A minor) - 1988 KB, slot gain 0.37

| Key | Role | File | Sound | Sources |
|---|---|---|---|---|
| C3 | kick | 00-kick.wav | 909-style kick: sine-triangle oscillator falling from 205 Hz to A1 (55 Hz) over 40 ms with a noise click, medium decay; pitch curve and click matched to a TR-909 recording | made |
| C#3 | cross-stick | 01-cross-stick.wav | analog rim shot: two bridged-T resonators at 1.67 kHz and 455 Hz | made |
| D3 | snare | 02-snare.wav | drum-machine snare: triangle tones at 190 and 338 Hz with a pitch blip, band-limited snappy noise decaying over 200 ms, short room | made |
| D#3 | snare-2 | 03-clap.wav | 909-style clap: four noise bursts through a 1.15 kHz band-pass and a short tail, matched to a TR-909 recording | made |
| E3 | ghost-snare | 04-ghost-snare.wav | soft short drum-machine snare for ghost notes | made |
| F3 | tom-low | 05-tom-a2.wav | analog tom on A2: sine with a pitch bend and a little pink noise | made |
| F#3 | hat-closed | 06-hat-closed.wav | 909-style closed hat: a real 14-inch closed hi-hat, high-passed and blended with a 6-bit copy, as the 909 stores its cymbals, cut to a TR-909 recording's decay | brd-hh-cl-cl |
| G3 | tom-mid | 07-tom-c3.wav | analog tom on C3: sine with a pitch bend and a little pink noise | made |
| G#3 | hat-pedal | 08-hat-pedal.wav | 808-style hat chick: six square oscillators through 3.4 and 7.1 kHz band-passes, very short | made |
| A3 | tom-high | 09-tom-e3.wav | analog tom on E3: sine with a pitch bend and a little pink noise | made |
| A#3 | hat-open | 10-hat-open.wav | 909-style open hat: a real open hi-hat, high-passed, 6-bit blend, cut to the 909's two-stage decay | brd-hh-open-cl |
| B3 | kick-2 | 11-kick-long.wav | 808-style bass drum: bridged-T sine on A1 with the 808's pitch drop (from about 80 Hz over 40 ms) and its long decay, matched to a TR-808 recording | made |
| C4 | crash | 12-crash.wav | 17-inch Sabian AAX crash (close and overhead), high-passed with a light 9-bit blend in the manner of sampled drum-machine cymbals | brd-crash-cl, brd-crash-oh |
| C#4 | ride | 13-ride.wav | 22-inch Sabian ride, bow (close and overhead), with a light 9-bit blend | brd-ride-cl, brd-ride-oh |
| D4 | rimshot | 14-rimshot.wav | 909-style rimshot: resonators at 1.55 and 8.04 kHz over a metallic cluster from 3.8 to 11 kHz, the partials measured from a TR-909 recording | made |
| D#4 | ride-bell | 15-ride-bell.wav | 22-inch Sabian ride, bell (close and overhead), with a light 10-bit blend | brd-ride-bell-cl, brd-ride-bell-oh |
| E4 | snare-3 | 16-snare-flam.wav | flam of the drum-machine snare: soft grace note 18 ms ahead | made |
| F4 | hat-half | 17-hat-half.wav | 909-style half-open hat from a real quarter-open hi-hat | brd-hh-qo-cl |
| F#4 | shaker | 18-shaker.wav | egg shaker, single forward stroke | fp-eggshaker-fast |
| G4 | perc-1 | 19-conga.wav | analog high conga on E4 | made |
| G#4 | perc-2 | 20-tambourine.wav | tambourine hit | vcsl-tamb2-hit |
| A4 | perc-3 | 21-clave.wav | analog clave: bridged-T resonator at 2.48 kHz | made |
| A#4 | bass-1 | 22-bass-a1.wav | analog mono bass on A1: saw and pulse through a ladder filter with a short envelope, sine sub | made |
| B4 | bass-2 | 23-bass-e2.wav | analog mono bass on E2, the fifth | made |
| C5 | tonal | 24-chord-am9.wav | Yamaha TX81Z FM electric piano voiced A3 E4 G4 B4 C5 (A minor 9) | vcsl-tx-fmpiano-c4-vl2, vcsl-tx-fmpiano-c5-vl2 |
| root C4 | keys | keys.wav | Yamaha TX81Z FM electric piano, middle C, mid velocity | vcsl-tx-fmpiano-c4-vl2 |

## Psytrance (145 BPM, F# minor) - 1674 KB, slot gain 0.348

| Key | Role | File | Sound | Sources |
|---|---|---|---|---|
| C3 | kick | 00-kick.wav | tight kick tuned to F#1 (46 Hz): fast sine sweep from 1.5 kHz, hard click, short tail | made |
| C#3 | cross-stick | 01-woodblock.wav | woodblock click in place of a cross-stick | vcsl-woodblock-click3 |
| D3 | snare | 02-snare.wav | 20x12 alder snare struck over tightly sprung microsnare wires (top and overhead), gated short with the attack lifted | fs-20m_tight-top, fs-20m_tight-oh |
| D#3 | snare-2 | 03-clap.wav | two real handclaps 6 ms apart, short room | vcsl-claps-rr1, vcsl-claps-rr3 |
| E3 | ghost-snare | 04-ghost-snare.wav | the same alder snare played softly | fs-20m_tight-top-low, fs-20m_tight-oh-low |
| F3 | tom-low | 05-frame-drum.wav | large frame drum tuned to F#2 | vcsl-framedrum-l-hit |
| F#3 | hat-closed | 06-hat-closed.wav | 14-inch hi-hat, tight, stick tip | un-hh-tight_tip |
| G3 | tom-mid | 07-darbuka-doum.wav | darbuka doum tuned to C#3 | vcsl-darbuka1 |
| G#3 | hat-pedal | 08-hat-pedal.wav | hi-hat foot chick (close mic) | brd-hh-chik-cl |
| A3 | tom-high | 09-bongo.wav | low bongo open hit | vcsl-bongo-l |
| A#3 | hat-open | 10-hat-open.wav | open hi-hat choked short for off-beats | un-hh-open_tip |
| B3 | kick-2 | 11-kick-deep.wav | longer, deeper kick on F#1 for breakdowns | made |
| C4 | crash | 12-crash.wav | 16-inch crash bow (close and overhead) | un-crash-bow, un-crash-oh |
| C#4 | ride | 13-ride.wav | 20-inch ride bow | un-ride-bow |
| D4 | rimshot | 14-darbuka-tak.wav | darbuka tak (rim stroke) | fp-darbuka-tak |
| D#4 | ride-bell | 15-ride-bell.wav | 20-inch ride bell | un-ride-bell |
| E4 | snare-3 | 16-snare-flam.wav | flam of the alder snare: soft grace note 18 ms ahead | fs-20m_tight-top, fs-20m_tight-oh |
| F4 | hat-half | 17-hat-half.wav | quarter-open hi-hat | un-hh-quarter_tip |
| F#4 | shaker | 18-shaker.wav | large shaker, single hit | vcsl-shaker-large-hit |
| G4 | perc-1 | 19-darbouka-tek.wav | high darbuka tek | sw-darbouka-hi |
| G#4 | perc-2 | 20-log-drum.wav | slit log drum tuned to F#3 | vcsl-slit-hi |
| A4 | perc-3 | 21-cabasa.wav | cabasa hit | vcsl-cabasa-hit |
| A#4 | bass-1 | 22-bass-fs1.wav | tight rolling bass on F#1: saw through a ladder filter with a fast envelope, sine sub | made |
| B4 | bass-2 | 23-bass-cs2.wav | tight bass on C#2, the fifth | made |
| C5 | tonal | 24-bass-fs2.wav | tight bass on F#2, the octave | made |
| root C4 | keys | keys.wav | warm analog-style pad: three drifting saws and a slow-PWM pulse through a soft low-pass, chorus, small hall (C4) | made |

## Lo-fi (82 BPM, D minor) - 2424 KB, slot gain 0.388

| Key | Role | File | Sound | Sources |
|---|---|---|---|---|
| C3 | kick | 00-kick.wav | 24x18 birch kick at medium velocity (close and overhead), warmed | brd-kick-cl-mid, brd-kick-oh-mid |
| C#3 | cross-stick | 01-cross-stick.wav | cross-stick on the 14-inch snare (top and overhead) | brd-sn-sidestick-top-hi, brd-sn-sidestick-oh-hi |
| D3 | snare | 02-snare-brush.wav | brush slap on a 14x8 wooden snare (top and overhead) | brd-sn-brush-top-max, brd-sn-brush-oh-max |
| D#3 | snare-2 | 03-snare-stick.wav | soft stick hit in the centre of the same snare | brd-sn-center-top-low, brd-sn-center-oh-low |
| E3 | ghost-snare | 04-ghost-brush.wav | soft brush tap for ghost notes | brd-sn-brush-top-low, brd-sn-brush-oh-low |
| F3 | tom-low | 05-tom-floor-brush.wav | 22-inch tom played with brushes | brd-t22-brush-cl, brd-t22-brush-oh |
| F#3 | hat-closed | 06-hat-closed.wav | 14-inch hi-hat, tight closed, stick | brd-hh-tc-cl, brd-hh-tc-oh |
| G3 | tom-mid | 07-tom-mid-brush.wav | 15-inch tom played with brushes | brd-t15-brush-cl, brd-t15-brush-oh |
| G#3 | hat-pedal | 08-hat-pedal.wav | hi-hat foot chick | brd-hh-chik-cl, brd-hh-chik-oh |
| A3 | tom-high | 09-tom-high-brush.wav | 14-inch tom played with brushes | brd-t14-brush-cl, brd-t14-brush-oh |
| A#3 | hat-open | 10-hat-open-brush.wav | open hi-hat struck with a brush | brd-hh-open_brush-cl-max, brd-hh-open_brush-oh-max |
| B3 | kick-2 | 11-kick-round.wav | second kick, snares off, kick mic, warmed | vd-kickmic-kick |
| C4 | crash | 12-crash-brush.wav | 17-inch crash swept with a brush | brd-crash-brush-cl-max, brd-crash-brush-oh-max |
| C#4 | ride | 13-ride.wav | 22-inch ride bow, stick, medium | brd-ride-cl, brd-ride-oh |
| D4 | rimshot | 14-rimshot.wav | soft rimshot on the 14-inch snare | brd-sn-rimshot-top-low, brd-sn-rimshot-oh-low |
| D#4 | ride-bell | 15-ride-bell.wav | 22-inch ride bell | brd-ride-bell-cl, brd-ride-bell-oh |
| E4 | snare-3 | 16-brush-sweep.wav | circular brush sweep on the snare, one stroke | brd-sn-stir-oh, brd-sn-stir-btm |
| F4 | hat-half | 17-hat-half-brush.wav | quarter-open hi-hat with a brush | brd-hh-qo_brush-cl-max, brd-hh-qo_brush-oh-max |
| F#4 | shaker | 18-shaker.wav | egg shaker | fp-eggshaker-fast |
| G4 | perc-1 | 19-tambourine.wav | tambourine, soft hit | vcsl-tamb1-hit |
| G#4 | perc-2 | 20-finger-snap.wav | finger snap in a small room | bp-snap-r-rr1 |
| A4 | perc-3 | 21-triangle.wav | triangle struck softly, left to ring | vcsl-triangle-p |
| A#4 | bass-1 | 22-bass-d2.wav | double bass pizzicato D2 (1958 Otto Rubner), warmed | dsm-d2_fa |
| B4 | bass-2 | 23-bass-a2.wav | double bass pizzicato A2, the fifth | dsm-a2_fa |
| C5 | tonal | 24-chord-dm9.wav | Wurlitzer EP200 electric piano at mezzo-piano voiced F3 A3 C4 E4 (rootless D minor 9), each note a real recording tuned to pitch, its sustain continued past the end of the recording by additive resynthesis of its own harmonics at their measured decay rates, softly rolled | wurli-eb3mp, wurli-ab3mp, wurli-db4mp, wurli-gb4mp |
| root C4 | keys | keys.wav | Osiris felt piano: a worn Yamaha C2 grand recorded at half-stick with the soft pedal and sustain pedal down, middle C at the louder of its two soft layers, edge and room mics blended, a little presence added | os-uc-sus-b-c3-vl2, os-uc-sus-c-c3-vl2 |

## Boom bap (90 BPM, C minor) - 2278 KB, slot gain 0.368

| Key | Role | File | Sound | Sources |
|---|---|---|---|---|
| C3 | kick | 00-kick.wav | 20-inch marching bass drum with its microsnare wires off (outside, inside and overhead mics) through compression, drive and a 12-bit 26 kHz sampler stage | un-k20-clean-out, un-k20-clean-in, un-k20-clean-oh |
| C#3 | cross-stick | 01-cross-stick.wav | cross-stick, same sampler stage | brd-sn-sidestick-top-hi, brd-sn-sidestick-oh-hi |
| D3 | snare | 02-snare.wav | 14x8 birch snare hit hard (top and overhead) through the sampler stage | fs-14s_basic-top-max, fs-14s_basic-oh-max |
| D#3 | snare-2 | 03-claps.wav | group of real handclaps | fs-clap-stack |
| E3 | ghost-snare | 04-ghost-snare.wav | the same birch snare played softly | fs-14s_basic-top-low, fs-14s_basic-oh-low |
| F3 | tom-low | 05-tom-floor.wav | floor tom through the sampler stage | sw-tom_floor |
| F#3 | hat-closed | 06-hat-closed.wav | tight closed hi-hat | sw-hat_tight |
| G3 | tom-mid | 07-tom-mid.wav | mid tom through the sampler stage | sw-tom_mlow |
| G#3 | hat-pedal | 08-hat-pedal.wav | hi-hat foot chick | sw-hat_foot |
| A3 | tom-high | 09-tom-high.wav | high tom through the sampler stage | sw-tom_mhi |
| A#3 | hat-open | 10-hat-open.wav | open hi-hat | sw-hat_open |
| B3 | kick-2 | 11-kick-buzz.wav | the same marching bass drum with one set of microsnare wires on, a buzzier second kick, through the sampler stage | un-k20-dirty-out, un-k20-dirty-in, un-k20-dirty-oh |
| C4 | crash | 12-crash.wav | crash cymbal | sw-crash |
| C#4 | ride | 13-ride.wav | ride cymbal | sw-ride |
| D4 | rimshot | 14-rimshot.wav | 13x9 birch snare rimshot (top and overhead) | fs-13b_rimshot-top, fs-13b_rimshot-oh |
| D#4 | ride-bell | 15-ride-bell.wav | ride bell | un-ride-bell |
| E4 | snare-3 | 16-snare-flam.wav | flam of the birch snare: soft grace note 21 ms ahead | fs-14s_basic-top-max, fs-14s_basic-oh-max |
| F4 | hat-half | 17-hat-half.wav | half-open hi-hat | sw-hat_half |
| F#4 | shaker | 18-maracas.wav | maracas | fp-maracas |
| G4 | perc-1 | 19-tambourine.wav | tambourine hit | fs-tamb |
| G#4 | perc-2 | 20-conga-slap.wav | conga muted slap | vcsl-conga-fm |
| A4 | perc-3 | 21-snare-edge.wav | snare struck near the edge, ringing | sw-snare-edge-top |
| A#4 | bass-1 | 22-bass-c2.wav | electric bass (Karoryfer Black and Blue Basses, dark black), fingered forte, C2, warmed | kbb-bass-c2 |
| B4 | bass-2 | 23-bass-g2.wav | the same electric bass on G2, the fifth | kbb-bass-g2 |
| C5 | tonal | 24-chord-cm9.wav | Rhodes Mark I voiced Eb3 G3 Bb3 D4 (rootless C minor 9) | jr-d3-v3, jr-g3-v3, jr-b3-v3, jr-d4-v3 |
| root C4 | keys | keys.wav | Rhodes Mark I Stage 73 (jRhodes3d), B3 at medium velocity raised a semitone to C4, lightly warmed | jr-b3-v3 |

## Percussive (110 BPM, D minor) - 1644 KB, slot gain 0.451

| Key | Role | File | Sound | Sources |
|---|---|---|---|---|
| C3 | kick | 00-cajon-bass.wav | cajon bass tone (rear and front mics) | sw-cajon-rear, sw-cajon-front |
| C#3 | cross-stick | 01-claves.wav | claves | vcsl-claves1 |
| D3 | snare | 02-cajon-slap.wav | flamenco cajon slap | fp-cajon-101 |
| D#3 | snare-2 | 03-handclap.wav | handclap | fp-handclap |
| E3 | ghost-snare | 04-cajon-ghost.wav | flamenco cajon ghost tap | fp-cajon-217 |
| F3 | tom-low | 05-frame-drum.wav | large frame drum tuned to A2 | vcsl-framedrum-l-hit |
| F#3 | hat-closed | 06-egg-shaker.wav | egg shaker | fp-eggshaker-fast |
| G3 | tom-mid | 07-conga.wav | conga open tone | vcsl-conga-n |
| G#3 | hat-pedal | 08-cabasa.wav | cabasa hit | vcsl-cabasa-hit |
| A3 | tom-high | 09-bongo.wav | high bongo open tone | vcsl-bongo-h |
| A#3 | hat-open | 10-tambourine-shake.wav | tambourine shake | vcsl-tamb2-shake |
| B3 | kick-2 | 11-djembe.wav | djembe bass and tone | sw-djembe-hi |
| C4 | crash | 12-gong.wav | gong, medium-soft stroke | vcsl-gong1-2-mp |
| C#4 | ride | 13-agogo-low.wav | agogo bell, low | vcsl-agogo-low |
| D4 | rimshot | 14-darbuka-tak.wav | darbuka tak | fp-darbuka-tak |
| D#4 | ride-bell | 15-agogo-high.wav | agogo bell, high | vcsl-agogo-high |
| E4 | snare-3 | 16-darbuka-slap.wav | darbuka slap | fp-darbuka-pa |
| F4 | hat-half | 17-guiro.wav | guiro short scrape | vcsl-guiro-hit |
| F#4 | shaker | 18-maracas.wav | maracas | fp-maracas |
| G4 | perc-1 | 19-log-drum.wav | slit log drum tuned to D3 | vcsl-slit-hi |
| G#4 | perc-2 | 20-woodblock.wav | woodblock | vcsl-woodblock-f |
| A4 | perc-3 | 21-castanets.wav | castanets | fp-castanets |
| A#4 | bass-1 | 22-hang-a3.wav | hang (D minor), A3 tone field | hang-a3 |
| B4 | bass-2 | 23-hang-d4.wav | hang (D minor), D4 tone field | hang-d4 |
| C5 | tonal | 24-hang-f4.wav | hang (D minor), F4 tone field | hang-f4 |
| root C4 | keys | keys.wav | Tanzanian kalimba (mbira), one plucked tine retuned to middle C | vcsl-kalimba-tz-cs3 |

## Sources

| Id | File | Author | Licence | SHA-256 |
|---|---|---|---|---|
| bp-snap-r-rr1 | [snap_r_rr1.wav](https://github.com/sfzinstruments/body_percussion/blob/4ac9d8966679c648b62fa10a188179e186b97f24/Samples/body/snap_r_rr1.wav) | body_percussion contributors (sfzinstruments) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 8ec0819c920c152e |
| brd-crash-brush-cl-max | [cr_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/crash_17/brush/cl/cr_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 92354ade7f27a7a2 |
| brd-crash-brush-oh-max | [cr_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/crash_17/brush/oh/cr_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | be7f7679491769ba |
| brd-crash-cl | [cr_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/crash_17/cr/cl/cr_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 051688364f567696 |
| brd-crash-oh | [cr_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/crash_17/cr/oh/cr_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | f6beb5f29038df2d |
| brd-hh-chik-cl | [ht_chik_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/chik/cl/ht_chik_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 4b9d338991e950e3 |
| brd-hh-chik-oh | [ht_chik_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/chik/oh/ht_chik_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2714c7674c3e6d5d |
| brd-hh-cl-cl | [ht_cl_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/cl/cl/ht_cl_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | ce3d062d8de07cb3 |
| brd-hh-open-cl | [ht_open_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/open/cl/ht_open_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | d4a380fc54b9cc72 |
| brd-hh-open_brush-cl-max | [ht_open_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/open_brush/cl/ht_open_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 1cf78cfabf7ace4c |
| brd-hh-open_brush-oh-max | [ht_open_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/open_brush/oh/ht_open_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 81fe6001377d31b2 |
| brd-hh-qo-cl | [ht_qo_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/qo/cl/ht_qo_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2dfaabea87f8bfea |
| brd-hh-qo_brush-cl-max | [ht_qo_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/qo_brush/cl/ht_qo_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b0ddf0fd17e29904 |
| brd-hh-qo_brush-oh-max | [ht_qo_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/qo_brush/oh/ht_qo_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 3915752c8eda46bc |
| brd-hh-tc-cl | [ht_tc_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/tc/cl/ht_tc_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 79f35988417de359 |
| brd-hh-tc-oh | [ht_tc_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/hihat_14/tc/oh/ht_tc_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 3296b1951cc3a411 |
| brd-kick-cl-mid | [k_vl8_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/kick_24/kick/kick/k_vl8_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 6ceac70ec47243b8 |
| brd-kick-oh-mid | [k_vl8_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/kick_24/kick/oh/k_vl8_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | c5578143ed73133b |
| brd-ride-bell-cl | [rd_bl_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/ride_22/bl/cl/rd_bl_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 53ecee1d14df1ff9 |
| brd-ride-bell-oh | [rd_bl_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/ride_22/bl/oh/rd_bl_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | bed76fe63376c5e9 |
| brd-ride-cl | [rd_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/ride_22/rd/cl/rd_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 0370a712af800ec5 |
| brd-ride-oh | [rd_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/ride_22/rd/oh/rd_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | ded108cf09901f9b |
| brd-sn-brush-oh-low | [sn_b_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/brush/oh/sn_b_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 4bf0921cef2dedcb |
| brd-sn-brush-oh-max | [sn_b_vl8_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/brush/oh/sn_b_vl8_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 08badcffcda2f803 |
| brd-sn-brush-top-low | [sn_b_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/brush/top/sn_b_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 5c1c6453986944f5 |
| brd-sn-brush-top-max | [sn_b_vl8_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/brush/top/sn_b_vl8_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 58ed675752b9529d |
| brd-sn-center-oh-low | [sn_center_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/center/oh/sn_center_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e32fb2bce2f6319b |
| brd-sn-center-top-low | [sn_center_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/center/top/sn_center_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2de28cea7b3ed523 |
| brd-sn-rimshot-oh-low | [sn_rims_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/rimshot/oh/sn_rims_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2a399ff0f286ba20 |
| brd-sn-rimshot-top-low | [sn_rims_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/rimshot/top/sn_rims_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | db6c208aa4bdb51c |
| brd-sn-sidestick-oh-hi | [sn_ss_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/sidestick/oh/sn_ss_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | f14dd19c397d66d3 |
| brd-sn-sidestick-top-hi | [sn_ss_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/sidestick/top/sn_ss_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | c968109e92644a97 |
| brd-sn-stir-btm | [sn_stir_dl2_rr1.wav](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/bstir/btm/sn_stir_dl2_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 5bdcaea1757f99f9 |
| brd-sn-stir-oh | [sn_stir_dl2_rr1.wav](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/snare_14/bstir/oh/sn_stir_dl2_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 5e38f8e625d92f7f |
| brd-t14-brush-cl | [t14_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_14/brush/cl/t14_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 32bc881f8de1de26 |
| brd-t14-brush-oh | [t14_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_14/brush/oh/t14_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 943a5f153289387c |
| brd-t15-brush-cl | [t15_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_15/brush/cl/t15_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 33c0e9c8bae3e479 |
| brd-t15-brush-oh | [t15_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_15/brush/oh/t15_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 9a347c06d64afeab |
| brd-t22-brush-cl | [t22_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_22/brush/cl/t22_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | d9d6c9ec3f24f4ae |
| brd-t22-brush-oh | [t22_b_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/tom_22/brush/oh/t22_b_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b72d2958059130f4 |
| dsm-a2_fa | [pizz_a2_fa.wav](https://github.com/sfzinstruments/dsmolken.double-bass/blob/c2985eb647109d2a8f30a70071e3e163339d7396/pizz/pizz_a2_fa.wav) | D. Smolken (1958 Otto Rubner double bass) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 5ebd55859f7829d7 |
| dsm-d2_fa | [pizz_d2_fa.wav](https://github.com/sfzinstruments/dsmolken.double-bass/blob/c2985eb647109d2a8f30a70071e3e163339d7396/pizz/pizz_d2_fa.wav) | D. Smolken (1958 Otto Rubner double bass) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 02404501bb3d561b |
| fp-cajon-101 | [101.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/CajonFlamenco/101.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | c3fc40f9952aee1d |
| fp-cajon-217 | [217.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/CajonFlamenco/217.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 00bb55717050d68e |
| fp-castanets | [01.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/Castanets/01.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7350a715e632e4e2 |
| fp-darbuka-pa | [pa_03_01.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/Darbuka/pa_03_01.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 37a67a8a56003d65 |
| fp-darbuka-tak | [tak_02_01.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/Darbuka/tak_02_01.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | f0cd311bc94c5508 |
| fp-eggshaker-fast | [fast_01.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/EggShaker/fast_01.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | fbcca3c038ce2fd2 |
| fp-handclap | [01_02.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/HandClap/01_02.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7250c9c9cadadbd7 |
| fp-maracas | [01_01.flac](https://github.com/freepats/world-percussion/blob/e54eb2912a0d6d4444ab205d52f778e27da0fc96/samples/Maracas/01_01.flac) | FreePats project (Xavimart, Gonzalo and Roberto; claves and conga from VCSL) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | d6b97acc149e0fc9 |
| fs-13b_rimshot-oh | [sn_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/13b_rimshot/oh/sn_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2453ce3e9c5fbb69 |
| fs-13b_rimshot-top | [sn_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/13b_rimshot/top/sn_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | d638e1944d408699 |
| fs-14s_basic-oh-low | [sn_vl1_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/14s_basic/oh/sn_vl1_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 4404b1ee571d0ace |
| fs-14s_basic-oh-max | [sn_vl9_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/14s_basic/oh/sn_vl9_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7f007d57a096475d |
| fs-14s_basic-top-low | [sn_vl1_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/14s_basic/top/sn_vl1_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 0ec6ee033c2d83b7 |
| fs-14s_basic-top-max | [sn_vl9_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/14s_basic/top/sn_vl9_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 597f87d99299c0af |
| fs-20m_tight-oh | [sn_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/20m_tight/oh/sn_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 423b94744ce4af9e |
| fs-20m_tight-oh-low | [sn_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/20m_tight/oh/sn_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 89a365f2526543ce |
| fs-20m_tight-top | [sn_vl5_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/20m_tight/top/sn_vl5_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 74efc89042508ee6 |
| fs-20m_tight-top-low | [sn_vl2_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/20m_tight/top/sn_vl2_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | f5845e89a7ee495a |
| fs-clap-stack | [clap_stack_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/xtra_claps/clap_stack_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 605ccc83f371308a |
| fs-tamb | [tamb_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.frankensnare/blob/9151c2d79fcbb73c65d63f78918d4ba7abc91a81/Samples/xtra_tamb/tamb_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 291898bbebedba3e |
| hang-a3 | [A3_01.flac](https://github.com/freepats/hang-D-minor/blob/fdeca2ec981ab374607f250bccb1452b531ac13a/samples/A3_01.flac) | FreePats project (Gonzalo and Roberto; performed by Mar) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 38e5ec3b11718beb |
| hang-d4 | [D4_01.flac](https://github.com/freepats/hang-D-minor/blob/fdeca2ec981ab374607f250bccb1452b531ac13a/samples/D4_01.flac) | FreePats project (Gonzalo and Roberto; performed by Mar) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | cb1567a9083c62ea |
| hang-f4 | [F4_01.flac](https://github.com/freepats/hang-D-minor/blob/fdeca2ec981ab374607f250bccb1452b531ac13a/samples/F4_01.flac) | FreePats project (Gonzalo and Roberto; performed by Mar) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 911fb657b02f306f |
| jr-b3-v3 | [A_059__B3_3.flac](https://github.com/sfzinstruments/jlearman.jRhodes3d/blob/4508215a0ec6613a2af19d6f4dc7b329e0e7bba0/jRhodes3d-mono/A_059__B3_3.flac) | Jeffrey Learman | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/) | 2179456a26e63bcb |
| jr-d3-v3 | [A_050__D3_3.flac](https://github.com/sfzinstruments/jlearman.jRhodes3d/blob/4508215a0ec6613a2af19d6f4dc7b329e0e7bba0/jRhodes3d-mono/A_050__D3_3.flac) | Jeffrey Learman | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/) | 4a53ea8d27ff13ab |
| jr-d4-v3 | [A_062__D4_3.flac](https://github.com/sfzinstruments/jlearman.jRhodes3d/blob/4508215a0ec6613a2af19d6f4dc7b329e0e7bba0/jRhodes3d-mono/A_062__D4_3.flac) | Jeffrey Learman | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/) | 80526fdb708accd3 |
| jr-g3-v3 | [A_055__G3_3.flac](https://github.com/sfzinstruments/jlearman.jRhodes3d/blob/4508215a0ec6613a2af19d6f4dc7b329e0e7bba0/jRhodes3d-mono/A_055__G3_3.flac) | Jeffrey Learman | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/) | d60baba22a8a1385 |
| kbb-bass-c2 | [darkblack_c3_f_rr1.wav](https://github.com/sfzinstruments/karoryfer.black-and-blue-basses/blob/6e7d674cdb41be7a54dbccb15472401ad01099b9/Samples/darkblack/reg/darkblack_c3_f_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2475b600fae46533 |
| kbb-bass-g2 | [darkblack_g3_f_rr1.wav](https://github.com/sfzinstruments/karoryfer.black-and-blue-basses/blob/6e7d674cdb41be7a54dbccb15472401ad01099b9/Samples/darkblack/reg/darkblack_g3_f_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 018376f19d3c68ad |
| os-uc-sus-b-c3-vl2 | [Piano_UC-Sus_MicB_C3_vl2.flac](https://github.com/sfzinstruments/Osiris_Piano/blob/18c6afccb60cff458edbf7c394571783e074e1e9/UC-Sus/B/Piano_UC-Sus_MicB_C3_vl2.flac) | Versilian Studios and Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 73e42b6f5141cb1c |
| os-uc-sus-c-c3-vl2 | [Piano_UC-Sus_MicC_C3_vl2.flac](https://github.com/sfzinstruments/Osiris_Piano/blob/18c6afccb60cff458edbf7c394571783e074e1e9/UC-Sus/C/Piano_UC-Sus_MicC_C3_vl2.flac) | Versilian Studios and Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 35b7246c67d6c866 |
| sw-cajon-front | [cajon_kick_vl12_rr1_front.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/cajon_kick/cajon_kick_vl12_rr1_front.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 45e19b9f5117ebca |
| sw-cajon-rear | [cajon_kick_vl12_rr1_rear.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/cajon_kick/cajon_kick_vl12_rr1_rear.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b40225f459114709 |
| sw-crash | [crash_vl7_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/crash/crash_vl7_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 032148e2623acb34 |
| sw-darbouka-hi | [darbouka_vl12_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/darbouka/darbouka_vl12_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 6f24d6aa9f684619 |
| sw-djembe-hi | [djembe_vl12_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/djembe/djembe_vl12_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2ad1af94f007beff |
| sw-hat_foot | [hh_foot_vl5_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/hat_foot/hh_foot_vl5_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b07a97ba0afe2944 |
| sw-hat_half | [hh_half_vl5_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/hat_half/hh_half_vl5_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2d3ad28561f45dff |
| sw-hat_open | [hh_open_vl8_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/hat_open/hh_open_vl8_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | a65388325cb14f6e |
| sw-hat_tight | [hh_tight_vl8_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/hat_tight/hh_tight_vl8_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7a7a6858afc9e476 |
| sw-ride | [ride_vl8_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/ride/ride_vl8_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e1dc40ba3c4b799b |
| sw-snare-edge-top | [snare_edge_vl9_rr1_top.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/snare_edge/snare_edge_vl9_rr1_top.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | c608ee9e307b4555 |
| sw-tom_floor | [tom_floor_vl7_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/tom_floor/tom_floor_vl7_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 38dd25c71adcd492 |
| sw-tom_mhi | [tom_mhi_vl5_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/tom_mhi/tom_mhi_vl5_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 75234d3c3e547701 |
| sw-tom_mlow | [tom_mlow_vl7_rr1.wav](https://github.com/sfzinstruments/karoryfer.swirly-drums/blob/c40dafe0011cb2e54c0c220ff0fa308a11fc60f5/Samples/tom_mlow/tom_mlow_vl7_rr1.wav) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2d8e55009a1b9284 |
| un-crash-bow | [cr_bow_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/c16/cl/rr1/cr_bow_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 4dddf377dd92b846 |
| un-crash-oh | [cr_bow_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/c16/oh/rr1/cr_bow_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e272ba8d32be4d39 |
| un-hh-open_tip | [hh_open_tip_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/h14/cl/rr1/hh_open_tip_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 0251bce7c76e1de3 |
| un-hh-quarter_tip | [hh_quarter_tip_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/h14/cl/rr1/hh_quarter_tip_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 350facde03ee3131 |
| un-hh-tight_tip | [hh_tight_tip_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/h14/cl/rr1/hh_tight_tip_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 03c2f315b5edea5e |
| un-k20-clean-in | [kick_clean_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/in/rr1/kick_clean_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 680de4fcac92e371 |
| un-k20-clean-oh | [kick_clean_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/oh/rr1/kick_clean_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | ca0f00788088ce4f |
| un-k20-clean-out | [kick_clean_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/out/rr1/kick_clean_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 5e7dd81b3b21d9d0 |
| un-k20-dirty-in | [kick_dirty_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/in/rr1/kick_dirty_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 551fdcbedd288fbc |
| un-k20-dirty-oh | [kick_dirty_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/oh/rr1/kick_dirty_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2b63a4db425243e7 |
| un-k20-dirty-out | [kick_dirty_vl7_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/k20/out/rr1/kick_dirty_vl7_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 2e7a2d25fc78e0b3 |
| un-ride-bell | [ride_bell_vl3_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/r20/cl/rr1/ride_bell_vl3_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 13b069bc514578ea |
| un-ride-bow | [ride_bow_vl4_rr1.flac](https://github.com/sfzinstruments/karoryfer.unruly-drums/blob/9bf75c2a1392f190cd1c264645653629f0b3a097/Samples/r20/cl/rr1/ride_bow_vl4_rr1.flac) | Karoryfer Samples | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | c7cc8348b27a6d93 |
| vcsl-agogo-high | [Agogo_High_v2_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Agogo%20Bells/Agogo_High_v2_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | f74a3100634a4372 |
| vcsl-agogo-low | [Agogo_Low_v2_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Agogo%20Bells/Agogo_Low_v2_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 36fb0e28c0ba3933 |
| vcsl-bongo-h | [BongoH_Hit1_v3_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Bongos/BongoH_Hit1_v3_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e93ed5c0fbafc3f1 |
| vcsl-bongo-l | [BongoL_Hit1_v3_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Bongos/BongoL_Hit1_v3_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 07986a1bc54b31da |
| vcsl-cabasa-hit | [Cabasa1_Hit_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Cabasa/Cabasa1_Hit_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 0290fec6f2e39d37 |
| vcsl-claps-rr1 | [Clap_rr1.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Claps/Clap_rr1.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 4c9f3fe4a34733b9 |
| vcsl-claps-rr3 | [Clap_rr3.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Claps/Clap_rr3.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e8c13dc41f31b479 |
| vcsl-claves1 | [Claves1_Hit_v3_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Claves/Claves1_Hit_v3_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 12285f65ed125f41 |
| vcsl-conga-fm | [Conga_HitFM_v2_rr1_Sum.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Conga/Conga_HitFM_v2_rr1_Sum.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 1a24a11a7dae6fdc |
| vcsl-conga-n | [Conga_HitN_v3_rr1_Sum.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Conga/Conga_HitN_v3_rr1_Sum.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 664365ac735d819c |
| vcsl-darbuka1 | [Darbuka_1_hit_vl2_rr1.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Darbuka/Darbuka_1_hit_vl2_rr1.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 9775c01e17a2713c |
| vcsl-framedrum-l-hit | [HDrumL_Hit_v3_rr1_Sum.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Membranophones/Struck%20Membranophones/Frame%20Drum/HDrumL_Hit_v3_rr1_Sum.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e0fa5a60d459df12 |
| vcsl-gong1-2-mp | [gong_2_mp.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Gong%201/gong_2_mp.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 8539b652ff198605 |
| vcsl-guiro-hit | [Guiro_Hit_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Guiro/Guiro_Hit_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e7d4bf1c28521e34 |
| vcsl-kalimba-tz-cs3 | [MBira3_pluck_Main_C#3_k16_50_100_rr2.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Plucked%20Idiophones/Kalimba%2C%20Tanzania/MBira3_pluck_Main_C%233_k16_50_100_rr2.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 8bf3cbb5812176bd |
| vcsl-shaker-large-hit | [LShaker_Hit_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Shaker%2C%20Large/LShaker_Hit_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 0d3d62742a6c01ec |
| vcsl-slit-hi | [LogDrumHi_MedM_v3_rr1_Sum.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Slit%20Drum/LogDrumHi_MedM_v3_rr1_Sum.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | e56b10659b821bbf |
| vcsl-tamb1-hit | [Tamb1_Hit_v2_rr1_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Tambourine%201/Tamb1_Hit_v2_rr1_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 885ebf1d70f8e888 |
| vcsl-tamb2-hit | [Tamb2_Hit_v2_rr2_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Tambourine%202/Tamb2_Hit_v2_rr2_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b9bb7020852c91ad |
| vcsl-tamb2-shake | [Tamb2_Shake_rr3_Mid.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Tambourine%202/Tamb2_Shake_rr3_Mid.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | af9eb210ae8a8e8a |
| vcsl-triangle-p | [triangle2_hit_p.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Triangles/Legacy/2/triangle2_hit_p.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 53749d16d1428f5e |
| vcsl-tx-fmpiano-c4-vl2 | [FMPiano_C4_vl2.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Electrophones/TX81Z/FM%20Piano/FMPiano_C4_vl2.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7578fbb7b8203d1c |
| vcsl-tx-fmpiano-c5-vl2 | [FMPiano_C5_vl2.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Electrophones/TX81Z/FM%20Piano/FMPiano_C5_vl2.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | b5d604f62d61b427 |
| vcsl-woodblock-click3 | [wood_click3_vl2.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Woodblock/wood_click3_vl2.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | eb93ee3fa02d6658 |
| vcsl-woodblock-f | [wood_click_f_rr1.wav](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/Idiophones/Struck%20Idiophones/Woodblock/wood_click_f_rr1.wav) | Versilian Studios LLC (Versilian Community Sample Library) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 86b690a393ad62d6 |
| vd-kickmic-kick | [kickmic_kick_snoff_vl4_rr1.flac](https://github.com/sfzinstruments/virtuosity_drums/blob/9f04cf9a734527edfbb0a4eee1f674e45bbf71bc/Samples/kickmic/kick/kickmic_kick_snoff_vl4_rr1.flac) | Versilian Studios (drummer Austin McMahon, recorded at Virtuosity Musical Instruments, Boston) | [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 27b2a5a46b0c361f |
| wurli-ab3mp | [ab3mp.flac](https://github.com/sfzinstruments/GregSullivan.E-Pianos/blob/8c3e581acda3594b553948ff0222d4f84a698376/Wurlitzer%20EP200/Samples/ab3mp.flac) | Greg Sullivan (sfz mapping by kinwie) | [CC-BY-3.0](https://creativecommons.org/licenses/by/3.0/) | 874fd338ca6c0a0b |
| wurli-db4mp | [db4mp.flac](https://github.com/sfzinstruments/GregSullivan.E-Pianos/blob/8c3e581acda3594b553948ff0222d4f84a698376/Wurlitzer%20EP200/Samples/db4mp.flac) | Greg Sullivan (sfz mapping by kinwie) | [CC-BY-3.0](https://creativecommons.org/licenses/by/3.0/) | fcf29c1dc18cf813 |
| wurli-eb3mp | [eb3mp.flac](https://github.com/sfzinstruments/GregSullivan.E-Pianos/blob/8c3e581acda3594b553948ff0222d4f84a698376/Wurlitzer%20EP200/Samples/eb3mp.flac) | Greg Sullivan (sfz mapping by kinwie) | [CC-BY-3.0](https://creativecommons.org/licenses/by/3.0/) | c0004e303ebd64d4 |
| wurli-gb4mp | [gb4mp.flac](https://github.com/sfzinstruments/GregSullivan.E-Pianos/blob/8c3e581acda3594b553948ff0222d4f84a698376/Wurlitzer%20EP200/Samples/gb4mp.flac) | Greg Sullivan (sfz mapping by kinwie) | [CC-BY-3.0](https://creativecommons.org/licenses/by/3.0/) | 8b9c4492d59e5fc1 |

Rebuild: `python3 -I -B tools/factory-kits/fetch_sources.py tools/factory-kits/sources.json <downloads>`, then `python3 -I -B tools/factory-kits/build_factory_kits.py tools/factory-kits/sources.json <downloads> assets/factory-kits`. Check with `python3 -I -B tools/factory-kits/check_factory_kits.py assets/factory-kits`; render 8-bar demo grooves with `python3 -I -B tools/factory-kits/render_kit_previews.py assets/factory-kits <preview dir>`.
