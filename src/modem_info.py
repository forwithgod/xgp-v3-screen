# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2025 zzzz0317

import json
import re
import subprocess


def _number(value):
    if value is None:
        return None
    match = re.search(r"[-+]?[0-9]+(?:\.[0-9]+)?", str(value))
    if not match:
        return None
    try:
        return float(match.group(0))
    except ValueError:
        return None


def format_number_short(value):
    number = _number(value)
    if number is None:
        return "-"
    if abs(number - round(number)) < 0.05:
        return str(int(round(number)))
    return f"{number:.1f}".rstrip("0").rstrip(".")


def find_progress(result_progress, names):
    for key, progress in result_progress.items():
        norm = key.upper().replace("-", "").replace("_", "")
        if norm in names:
            return progress
    return None


def metric_bar_data(progress):
    if progress is None:
        return "-", "0", "0", "1"
    value = progress.get("value")
    minimum = progress.get("min_value")
    maximum = progress.get("max_value")
    unit = (progress.get("unit") or "").strip()
    if _number(value) is None:
        return "-", "0", "0", "1"
    value_text = format_number_short(value)
    min_text = format_number_short(minimum) if _number(minimum) is not None else "0"
    max_text = format_number_short(maximum) if _number(maximum) is not None else "1"
    if _number(maximum) is not None:
        text = f"{value_text}/{max_text}{unit}"
    else:
        text = f"{value_text} {unit}".strip()
    return text, value_text, min_text, max_text


def get_sinr(result, result_progress, sinr_value):
    for source in (sinr_value, result.get("SINR")):
        value = _number(source)
        if value is not None:
            return value
    for key, progress in result_progress.items():
        if key.upper() in ("SINR", "SNR", "SSSINR", "NRSNR"):
            value = _number(progress.get("value"))
            if value is not None:
                return value
    return None


def format_modem(item, target_keys):
    data = item.get("modem_info", [])
    if not isinstance(data, list) or len(data) == 0:
        return None

    result = {}
    result_progress = {}
    sinr_value = None
    for entry in data:
        if not isinstance(entry, dict):
            continue
        key = entry.get("key")
        if str(key).upper() == "SINR":
            sinr_value = str(entry.get("value", "")).strip()
        if key in target_keys:
            result[key] = str(entry.get("value", "")).strip()
        elif entry.get("type") == "progress_bar" and entry.get("class") == "Cell Information":
            sig_key = str(entry.get("key", "")).replace(" ", "")
            if not sig_key:
                continue
            result_progress[sig_key] = {
                "value": str(entry.get("value", "0")),
                "min_value": str(entry.get("min_value", "0")),
                "max_value": str(entry.get("max_value", "0")),
                "unit": str(entry.get("unit", "")),
            }

    identity_keys = ("revision", "manufacturer", "name", "ISP")
    if not any(result.get(k, "") not in ("", "unknown", "????") for k in identity_keys):
        return None

    default_value = "-"
    sim_status = result.get("SIM Status", result.get("sim_status", "unknown"))
    if sim_status == "miss":
        default_value = "无SIM卡"

    network_mode = (
        result.get("network_mode")
        or result.get("Network Mode")
        or result.get("network_type")
        or result.get("Network Type")
        or "unknown"
    )
    for suffix in (" Mode", " mode"):
        if suffix in network_mode:
            network_mode = network_mode.split(suffix, 1)[0]
            break

    if result.get("ISP", "????") == "????":
        result["ISP"] = f"{result.get('MMC', result.get('MCC', ''))}{result.get('MNC', default_value)}"
        isp_map = {
            "46000": "中国移动", "46002": "中国移动", "46007": "中国移动",
            "46001": "中国联通", "46006": "中国联通", "46009": "中国联通",
            "46003": "中国电信", "46005": "中国电信", "46011": "中国电信",
            "46015": "中国广电",
            "46020": "中国铁通",
        }
        result["ISP"] = isp_map.get(result["ISP"], result["ISP"])
    isp_map = {
        "China Mobile": "中国移动",
        "China Unicom": "中国联通",
        "China Telecom": "中国电信",
        "China Broadnet": "中国广电",
    }
    if result.get("ISP") in isp_map:
        result["ISP"] = isp_map[result["ISP"]]

    sinr = get_sinr(result, result_progress, sinr_value)
    rsrq_progress = find_progress(result_progress, ("RSRQ", "SSRSRQ"))
    rsrp_progress = find_progress(result_progress, ("RSRP", "SSRSRP"))
    sinr_progress = find_progress(result_progress, ("SINR", "SNR", "SSSINR", "NRSNR"))
    rsrq_text, rsrq_val, rsrq_min, rsrq_max = metric_bar_data(rsrq_progress)
    rsrp_text, rsrp_val, rsrp_min, rsrp_max = metric_bar_data(rsrp_progress)
    if sinr_progress is not None:
        sinr_text, sinr_val, sinr_min, sinr_max = metric_bar_data(sinr_progress)
    elif sinr is not None:
        sinr_val = format_number_short(sinr)
        sinr_text = f"{sinr_val} dB"
        sinr_min = "0"
        sinr_max = "30"
    else:
        sinr_text, sinr_val, sinr_min, sinr_max = "-", "0", "0", "1"

    band_value = (result.get("Band") or result.get("band") or "").strip()
    if band_value.isdigit():
        band_value = "n" + band_value
    elif band_value.lower().startswith("n"):
        band_value = "n" + band_value[1:]
    if band_value in ("", "unknown", "????"):
        band_value = default_value

    return [
        f"temperature:{result.get('temperature', default_value)}",
        f"band:{band_value}",
        f"isp:{result.get('ISP', default_value)}",
        f"rsrq:{rsrq_text}",
        f"rsrqvalue:{rsrq_val}",
        f"rsrqmin:{rsrq_min}",
        f"rsrqmax:{rsrq_max}",
        f"rsrp:{rsrp_text}",
        f"rsrpvalue:{rsrp_val}",
        f"rsrpmin:{rsrp_min}",
        f"rsrpmax:{rsrp_max}",
        f"sinr:{sinr_text}",
        f"sinrvalue:{sinr_val}",
        f"sinrmin:{sinr_min}",
        f"sinrmax:{sinr_max}",
        f"networkmode:{network_mode}",
    ]


def get_modem_info():
    try:
        result = subprocess.run(
            ['/usr/libexec/rpcd/modem_ctrl', 'call', 'info'],
            capture_output=True,
            text=True,
            check=True
        )
        data = json.loads(result.stdout)
    except (subprocess.CalledProcessError, json.JSONDecodeError, OSError):
        return "modem_count:0"

    target_keys = {
        'revision', 'manufacturer', 'name',
        'temperature', 'Band', 'band', 'ISP',
        'SIM Status', 'sim_status',
        'network_mode', 'Network Mode', 'network_type', 'Network Type',
        'MMC', 'MCC', 'MNC',
    }

    infos = data.get("info", [])
    if not isinstance(infos, list):
        infos = []

    modems = []
    for item in infos:
        if not isinstance(item, dict):
            continue
        lines = format_modem(item, target_keys)
        if lines:
            modems.append(lines)

    out = [f"modem_count:{len(modems)}"]
    for idx, lines in enumerate(modems):
        out.extend(f"modem{idx}_{line}" for line in lines)
    return "\n".join(out)


if __name__ == '__main__':
    print(get_modem_info())
