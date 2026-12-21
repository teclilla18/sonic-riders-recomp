# Sonic Riders for the PlayStation 5 - the console's address for upload.sh, klog.sh and collect.py (sourced).
# First of: the PS5_HOST environment variable, PS5_Vulkan/.env's PS5_HOST (as the Brawl port's tools use).
# SPDX-License-Identifier: MIT
ps5_host() {
    local root=$1
    if [[ -n ${PS5_HOST:-} ]]; then echo "$PS5_HOST"; return; fi
    local env=${PS5_VULKAN_DIR:-$root/../PS5_Vulkan}/.env
    [[ -f $env ]] && sed -n 's/^PS5_HOST=//p' "$env" | tr -d '"\r' | head -1
}
