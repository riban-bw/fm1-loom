#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# tests/host/plugins_mute_test.c (the DSP with plugins taken away)
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build/gen build/host
[ -f build/gen/wavetables.h ] || "${PYTHON:-python3}" tools/gen_wavetables.py build/gen/wavetables.h
[ -f build/gen/samples.h ] || "${PYTHON:-python3}" tools/gen_samples.py build/gen/samples.h >/dev/null
"${PYTHON:-python3}" tools/gen_presets.py build/gen/presets.h
[ -f build/gen/breaks.bin ] || "${PYTHON:-python3}" tools/loom_samples.py build --no-factory build/gen/breaks.bin breaks >/dev/null
${CC:-cc} -O1 -ffp-contract=off -std=c11 -Wall -DPLAT_HOST -Iapp/dsp -Itests/host -Ibase/include -Ibuild/gen -fsanitize=address,undefined \
    -o build/host/plugins_mute_test tests/host/plugins_mute_test.c app/dsp/synth.c app/dsp/efx.c app/dsp/drumline.c app/dsp/d909.c \
    app/dsp/digisophie.c app/dsp/sample.c app/dsp/bass303.c app/dsp/fx.c
build/host/plugins_mute_test
