#!/usr/bin/env python3
"""Exercise the actual linked ARM926 web API, UI and settings without network I/O."""
from argparse import ArgumentParser
from json import dumps, loads
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_BLOCK, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_SP, UC_CPU_ARM_926)
from test_boot import ENTRY, SDRAM, load_symbols


def verify(build, symbols):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.reg_write(UC_ARM_REG_CPSR, 0xd3)
    stack = symbols["__stack_top"]
    cpu.mem_map(SDRAM, stack - SDRAM)
    image = (build / "openNoxon.bin").read_bytes()
    cpu.mem_write(SDRAM, image[symbols["__runtime_load"] - ENTRY:])
    page_start = symbols["nx_web_page_start"]
    page = bytes(cpu.mem_read(page_start, symbols["nx_web_page_end"] - page_start))
    source = (Path(__file__).resolve().parents[1] / "web/ui/device.html").read_bytes()
    assert page == source.replace(b"{{LOCAL_TOKEN}}", b"")
    assert b"station_import" in page and b"exportSettings" in page
    workspace = 0x60180000
    assert symbols["__bss_end"] < workspace and workspace + 0x6000 < stack - 65536
    scratch = workspace + 0x4000
    sentinel = stack - 4

    def call(name, first=0, second=0):
        cpu.reg_write(UC_ARM_REG_SP, stack)
        cpu.reg_write(UC_ARM_REG_LR, sentinel)
        cpu.reg_write(UC_ARM_REG_R0, first)
        cpu.reg_write(UC_ARM_REG_R1, second)
        cpu.emu_start(symbols["nx_" + name], sentinel, count=3_000_000)
        assert cpu.reg_read(UC_ARM_REG_PC) == sentinel and cpu.reg_read(UC_ARM_REG_SP) == stack
        return cpu.reg_read(UC_ARM_REG_R0)

    def state():
        size = call("web_device_state", workspace, 12288)
        assert 0 < size < 12288
        return loads(bytes(cpu.mem_read(workspace, size)))

    def command(action, **fields):
        raw = dumps(dict(action=action, **fields)).encode()
        cpu.mem_write(workspace, raw)
        assert call("web_control", workspace, len(raw)) == 1

    # Count ARM instructions, not CPU cycles. Include the sections before
    # the first and after the last hardware poll in each API call.
    service = symbols["nx_board_service"]
    gaps = [0]

    def block(_cpu, address, size, _context):
        if address == service:
            gaps.append(0)
        gaps[-1] += size // 4

    def measured(label, operation, limit, polls):
        gaps[:] = [0]
        result = operation()
        assert len(gaps) > polls and max(gaps) <= limit, (label, gaps)
        return result

    hook = cpu.hook_add(UC_HOOK_BLOCK, block)
    for count in (7, 14):
        call("init")
        command("station_import", stations=[
            [f"Station {i}", f"http://example.test/stream/name/192kbps/{i}"] for i in range(count)])
        command("play", station=0)
        assert call("poll") == 1  # NX_OPEN_STREAM
        call("player_result_for", call("action_id"), 2)  # NX_PLAYING
        before = measured("initial GET", state, 45_000, 2)
        measured("move", lambda: command("station_move", station=0, value=count - 1,
                                        revision=before["station_revision"]), 28_000, 1)
        moved = measured("GET after move", state, 45_000, 2)
        assert moved["station_revision"] != before["station_revision"]
        command("brightness", value=50)
        dimmed = measured("GET after dimming", state, 18_000, 2)
        assert dimmed["brightness"] == 50 and dimmed["station_revision"] == moved["station_revision"]
        assert dimmed["player"]["station"] == count - 1 and dimmed["player"]["status"] == "Wiedergabe"
        assert sum(gaps) < 36_000, ("cached GET", gaps)
    cpu.hook_del(hook)

    call("init")
    default = state()
    assert default["language"] == "de" and len(default["stations"]) == 6
    assert default["standby"] is False
    command("key", value=38)
    standby = state()
    assert standby["standby"] is True and not any(row.strip() for row in standby["screen"])
    command("key", value=38)
    awake = state()
    assert awake["standby"] is False and awake["screen"][0].strip() == "openNoxon"
    command("preset_save", slot=1, station=5)
    command("station_move", station=5, value=0)
    assert state()["presets"][0] == 0
    command("station_edit", station=0, name="TEST", url="http://example.test/stream")
    assert state()["stations"][0] == "TEST"
    command("station_delete", station=0)
    assert state()["presets"][0] == -1
    entries = [[str(i).ljust(32, '"'), "http://example.test/".ljust(191, chr(92))]
               for i in range(14)]
    command("station_import", stations=entries)
    command("preset_save", slot=3, station=13)
    for index, code in enumerate(("de", "en", "es", "fr")):
        command("language", value=index)
        assert call("config_snapshot", scratch, 4096) == 4096
        call("init")
        assert call("config_restore", scratch, 4096) == 1
        data = state()
        assert data["language"] == code and data["presets"][2] == 13
        assert data["screen"][4].strip() == ("Einstellungen", "Settings", "Ajustes", "Reglages")[index]
        assert list(map(list, zip(data["stations"], data["station_urls"]))) == entries
    for key in (32, 2, 2, 2, 2, 2, 4, 2, 4):  # Settings, Language, then German.
        call("key", key)
    assert state()["language"] == "de"
    print("ARM926 web UI: embedded HTML, station edits, 14-row import, presets, 4 languages and cold settings restore passed")
    if "nx_mqtt_app_receive" in symbols:
        call("init")
        cpu.mem_write(workspace, b"020000000001\0")
        call("web_set_mqtt_available", workspace)
        command("mqtt", enabled=True, host="192.0.2.3", port=31883, username="radio",
                password="Test-Only-Key")
        command("preset_save", slot=1, station=5)
        call("use_fine_brightness")
        assert state()["mqtt"]["has_password"] and "Test-Only-Key" not in str(state())
        assert call("config_snapshot", scratch, 4096) == 2048
        while call("poll"):
            pass
        alarm = b'{"id":"arm-alarm","action":"play","preset":1,"volume":40,"brightness":20,"muted":false}'
        cpu.mem_write(workspace, alarm)
        assert call("mqtt_app_receive", workspace, len(alarm)) == 1
        assert call("poll") == 3  # NX_SET_VOLUME
        assert call("poll") == 4  # NX_SET_BRIGHTNESS
        assert call("poll") == 1  # NX_OPEN_STREAM
        request = call("action_id")
        assert call("volume") == (1 << 32) - 42 and call("brightness") == 20
        size = call("mqtt_app_result", workspace, 96)
        assert loads(bytes(cpu.mem_read(workspace, size))) == {"id": "arm-alarm", "status": "accepted"}
        call("mqtt_app_result_sent")
        call("player_result_for", request, 2)
        call("mqtt_app_tick")
        size = call("mqtt_app_result", workspace, 96)
        assert loads(bytes(cpu.mem_read(workspace, size))) == {"id": "arm-alarm", "status": "playing"}
        size = call("mqtt_app_state", workspace, 192)
        assert loads(bytes(cpu.mem_read(workspace, size))) == {
            "player": "playing", "station": "Sunshine Live", "volume": 40, "brightness": 20,
            "muted": False
        }
        call("init")
        assert call("config_restore", scratch, 2048) == 1
        assert state()["mqtt"]["port"] == 31883 and state()["mqtt"]["has_password"]
        assert state()["brightness"] == 60 and state()["player"]["status"] == "Gestoppt"
        print("ARM926 MQTT: write-only credentials, V5 restore, scene before audio and correlated results passed")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    verify(args.build, load_symbols(args.nm, args.build / "openNoxon.elf"))
