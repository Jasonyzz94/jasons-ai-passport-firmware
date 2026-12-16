#!/usr/bin/env bash
set -euo pipefail

mode="${1:---all}"
repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
    cat >&2 <<USAGE
Usage: $0 [--all|--static|--firmware]

Environment:
  ACTIONLINT=fetch    (default) use ACTIONLINT_BIN, actionlint on PATH, or the
                      cached binary; otherwise download the checksum-pinned release.
  ACTIONLINT=offline  never download; use a local binary if one exists, otherwise
                      report "actionlint: SKIPPED" and continue.
  ACTIONLINT=<path>   use this actionlint executable.
  ACTIONLINT_BIN      preinstalled actionlint, honoured by fetch and offline.
USAGE
}

# Print the actionlint executable to use, or nothing when offline mode finds none.
resolve_actionlint() {
    local mode="${ACTIONLINT:-fetch}"
    local candidate

    case "${mode}" in
        fetch|offline) ;;
        *)
            if [[ -f "${mode}" && -x "${mode}" ]]; then
                printf '%s\n' "${mode}"
                return 0
            fi
            echo "ERROR: ACTIONLINT must be fetch, offline, or an executable path (got '${mode}')" >&2
            return 2
            ;;
    esac

    candidate="${ACTIONLINT_BIN:-}"
    if [[ -z "${candidate}" ]]; then
        candidate="$(command -v actionlint || true)"
    fi
    if [[ -n "${candidate}" && -x "${candidate}" ]]; then
        printf '%s\n' "${candidate}"
        return 0
    fi
    if [[ "${mode}" == "offline" ]]; then
        ./tools/install-actionlint.sh --cached-only || true
        return 0
    fi
    ./tools/install-actionlint.sh
}

run_static_checks() {
    local actionlint_bin
    local actionlint_skipped=0
    local test_dir
    local dead_strip_flag

    # Apple ld does not accept --gc-sections; -dead_strip is the equivalent.
    dead_strip_flag="-Wl,--gc-sections"
    if [[ "$(uname -s)" == "Darwin" ]]; then
        dead_strip_flag="-Wl,-dead_strip"
    fi

    python3 tools/check_repo.py
    python3 tools/check_glyphs.py

    actionlint_bin="$(resolve_actionlint)"
    if [[ -n "${actionlint_bin}" ]]; then
        "${actionlint_bin}" -color .github/workflows/*.yml
        echo "actionlint: PASS"
    else
        actionlint_skipped=1
        echo "actionlint: SKIPPED (offline mode: ACTIONLINT=offline and no local binary)"
    fi

    test_dir="$(mktemp -d /tmp/ai-passport-host-tests.XXXXXX)"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_ui_pixel_math.c main/ui_pixel_math.c \
        -o "${test_dir}/test_ui_pixel_math"
    "${test_dir}/test_ui_pixel_math"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_demo_navigation.c main/demo_navigation.c \
        -o "${test_dir}/test_demo_navigation"
    "${test_dir}/test_demo_navigation"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_key_guard.c -o "${test_dir}/test_key_guard"
    "${test_dir}/test_key_guard"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Icomponents/bsp/src \
        tests/test_bsp_display_rounding.c components/bsp/src/bsp_display_rounding.c \
        -o "${test_dir}/test_bsp_display_rounding"
    "${test_dir}/test_bsp_display_rounding"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Icomponents/bsp/src \
        tests/test_bsp_es8311_sleep_check.c components/bsp/src/bsp_es8311_sleep_check.c \
        -o "${test_dir}/test_bsp_es8311_sleep_check"
    "${test_dir}/test_bsp_es8311_sleep_check"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/battery_stubs -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_battery.c -o "${test_dir}/test_bsp_battery"
    "${test_dir}/test_bsp_battery"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_button.c -o "${test_dir}/test_bsp_button"
    "${test_dir}/test_bsp_button"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_lvgl_init.c components/bsp/src/bsp_display_rounding.c \
        -o "${test_dir}/test_bsp_lvgl_init"
    "${test_dir}/test_bsp_lvgl_init"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/audio_stubs -Icomponents/bsp/include -Icomponents/bsp/src \
        tests/test_bsp_audio_recovery.c components/bsp/src/bsp_es8311_sleep_check.c \
        -o "${test_dir}/test_bsp_audio_recovery"
    "${test_dir}/test_bsp_audio_recovery"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_pomodoro.c main/pomodoro.c -o "${test_dir}/test_pomodoro"
    "${test_dir}/test_pomodoro"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_tank_tap.c main/tank_tap.c -lm -o "${test_dir}/test_tank_tap"
    "${test_dir}/test_tank_tap"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_tank_sim.c main/tank_sim.c -lm -o "${test_dir}/test_tank_sim"
    "${test_dir}/test_tank_sim"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_tank_art.c main/tank_art.c main/tank_art_tables.c main/tank_sim.c -lm -o "${test_dir}/test_tank_art"
    "${test_dir}/test_tank_art"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_tank_app.c main/tank_app.c main/tank_sim.c -lm -o "${test_dir}/test_tank_app"
    "${test_dir}/test_tank_app"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_icons.c main/icons.c -o "${test_dir}/test_icons"
    "${test_dir}/test_icons"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_audio_dsp.c main/audio_dsp.c -lm -o "${test_dir}/test_audio_dsp"
    "${test_dir}/test_audio_dsp"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_hid_keymap.c main/hid_keymap.c -o "${test_dir}/test_hid_keymap"
    "${test_dir}/test_hid_keymap"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_ble_sec.c main/ble_sec.c -o "${test_dir}/test_ble_sec"
    "${test_dir}/test_ble_sec"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_link_proto.c main/link_proto.c main/audio_dsp.c -lm -o "${test_dir}/test_link_proto"
    "${test_dir}/test_link_proto"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_noise_gen.c main/noise_gen.c -o "${test_dir}/test_noise_gen"
    "${test_dir}/test_noise_gen"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_ics_parse.c main/ics_parse.c -o "${test_dir}/test_ics_parse"
    "${test_dir}/test_ics_parse"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_pet.c main/pet.c -o "${test_dir}/test_pet"
    "${test_dir}/test_pet"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_breath.c main/breath.c -o "${test_dir}/test_breath"
    "${test_dir}/test_breath"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_voice_cfg.c main/voice_cfg.c -o "${test_dir}/test_voice_cfg"
    "${test_dir}/test_voice_cfg"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
        tests/test_wifi_list.c main/wifi_list.c -o "${test_dir}/test_wifi_list"
    "${test_dir}/test_wifi_list"
    for demo in audio low_power ble wifi; do
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
            -ffunction-sections -fdata-sections -Itests/demo_stubs -Imain \
            "tests/test_demo_${demo}_runtime.c" "${dead_strip_flag}" \
            -o "${test_dir}/test_demo_${demo}_runtime"
        "${test_dir}/test_demo_${demo}_runtime"
    done
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_battery_profile.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_deep_sleep_contract.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_key_wake_contract.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_check_repo.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_check_glyphs.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_verify_firmware.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_archive_firmware.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_install_passport_skills.py
    # 直连天气转换用到 ESP-IDF 自带的 cJSON;没激活 ESP-IDF 时跳过。
    if [[ -n "${IDF_PATH:-}" && -f "${IDF_PATH}/components/json/cJSON/cJSON.c" ]]; then
        "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Imain -I"${IDF_PATH}/components/json/cJSON" \
            tests/test_weather_shape.c main/weather_shape.c "${IDF_PATH}/components/json/cJSON/cJSON.c" \
            -lm -o "${test_dir}/test_weather_shape"
        "${test_dir}/test_weather_shape"
    else
        echo "weather shape tests: SKIPPED (activate ESP-IDF for cJSON)"
    fi
    # 中转服务器测试需要 aiohttp/anthropic(server/requirements.txt);没装时跳过并明确报告。
    if "${SERVER_PYTHON:-python3}" -c "import aiohttp, anthropic" 2>/dev/null; then
        PYTHONDONTWRITEBYTECODE=1 "${SERVER_PYTHON:-python3}" -m unittest discover -s server/tests -q
    else
        echo "Server tests: SKIPPED (install server/requirements.txt or set SERVER_PYTHON)"
    fi
    rm -rf "${test_dir}"
    echo "Host tests: PASS"
    if [[ "${actionlint_skipped}" == 1 ]]; then
        echo "Static checks: PASS with actionlint SKIPPED (report it as not run)"
    fi
}

run_firmware_checks() (
    local validation_build_dir

    if ! command -v idf.py >/dev/null 2>&1; then
        echo "ERROR: idf.py is not available; activate ESP-IDF 5.5.3 first." >&2
        return 1
    fi

    validation_build_dir="$(mktemp -d /tmp/ai-passport-firmware.XXXXXX)"
    trap 'case "${validation_build_dir}" in /tmp/ai-passport-firmware.*) rm -rf -- "${validation_build_dir}" ;; esac' EXIT

    SDKCONFIG_DEFAULTS="${repo_root}/sdkconfig.defaults" \
        idf.py -B "${validation_build_dir}" \
        -D "SDKCONFIG=${validation_build_dir}/sdkconfig" build
    idf.py -B "${validation_build_dir}" merge-bin \
        -o "${validation_build_dir}/FoloToy-AI-Passport-full.bin"
    python3 tools/verify_firmware.py "${validation_build_dir}"
    PYTHONDONTWRITEBYTECODE=1 python3 tools/archive_firmware.py create \
        "${validation_build_dir}" --archive-root "${repo_root}/build/firmware"
    mkdir -p "${repo_root}/build"
    install -m 0644 \
        "${validation_build_dir}/FoloToy-AI-Passport-full.bin" \
        "${repo_root}/build/FoloToy-AI-Passport-full.bin"
    echo "Firmware build: PASS"
)

cd "${repo_root}"
case "${mode}" in
    --all)
        run_static_checks
        run_firmware_checks
        ;;
    --static)
        run_static_checks
        ;;
    --firmware)
        run_firmware_checks
        ;;
    -h|--help)
        usage
        ;;
    *)
        usage
        exit 2
        ;;
esac
