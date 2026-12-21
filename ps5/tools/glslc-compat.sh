#!/bin/sh
# Sonic Riders for the PlayStation 5 - glslc's arguments, for glslang when shaderc's glslc is not installed.
#
#   glslc-compat.sh -fshader-stage=STAGE --target-env=vulkan1.1 -O -o OUT IN
#
# The only form tools/embed_shaders.py and tools/gen_shaders.py --vk use. glslang (glslangValidator, or the
# glslang the Brawl Recompiled port's toolchain built) writes the same SPIR-V, unoptimised; RADV's own compiler
# optimises every shader anyway. Ubuntu: sudo apt install glslang-tools (or glslc, which is used instead).
# SPDX-License-Identifier: MIT
stage= env=vulkan1.1 out= in=
while [ $# -gt 0 ]; do
    case $1 in
    -fshader-stage=*) stage=${1#-fshader-stage=} ;;
    --target-env=*) env=${1#--target-env=} ;;
    -O) ;;
    -o) out=$2; shift ;;
    *) in=$1 ;;
    esac
    shift
done
for tool in glslangValidator glslang; do
    if command -v "$tool" >/dev/null 2>&1; then
        exec "$tool" -V --target-env "$env" -S "$stage" -o "$out" "$in"
    fi
done
echo "glslc-compat.sh: no glslc, glslangValidator or glslang on PATH (sudo apt install glslang-tools)" >&2
exit 2
