#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - the PS5 payload SDK at its pin, from ../PS5_PayloadSDK.
#
#   bash ps5/tools/setup-deps.sh
#
# Mihawk's SDK fork at the revision PS5_Dusklight and the Brawl Recompiled port pin (611893f), installed by the
# fork's own platform/tools/setup-sdk.sh into .deps/native/ps5-payload-sdk (once). To use an SDK that is already
# installed (the Brawl port's: BrawlRecompiled/.deps/native/ps5-payload-sdk), set PS5_PAYLOAD_SDK to it instead.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
deps=$root/.deps
sdk_revision=611893fc25ef3e138f5bc2c90d829d8b58174cd2
say() { echo "setup-deps.sh: $*" >&2; }
sdk=$deps/native/ps5-payload-sdk
fork=${PS5_PAYLOAD_SDK_FORK:-$root/../PS5_PayloadSDK}
if [[ ! -f $sdk/.ps5-sdk-revision || $(<"$sdk/.ps5-sdk-revision") != "$sdk_revision" ]]; then
    [[ -d $fork/.git ]] || { say "no SDK fork at $fork: git clone https://github.com/mihawk-99/PS5_PayloadSDK there"; exit 2; }
    git -C "$fork" cat-file -e "$sdk_revision^{commit}" 2>/dev/null ||
        git -C "$fork" fetch -q origin "$sdk_revision" ||
        { say "the SDK fork at $fork does not have $sdk_revision"; exit 2; }
    mkdir -p "$deps/native"
    tree=$(mktemp -d)
    git -C "$fork" archive "$sdk_revision" | tar -x -C "$tree"
    bash "$tree/platform/tools/setup-sdk.sh" "$sdk" "$sdk_revision" "$deps/native" >&2
    rm -rf -- "$tree"
fi
[[ -x $sdk/bin/prospero-lld && -d $sdk/target/include ]] || { say "the pinned PS5 payload SDK is incomplete"; exit 2; }
