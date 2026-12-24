"""为 CI 与本地构建生成同一份无设备凭据的 ESP32-S3 刷机包。"""

import argparse
import configparser
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "portable"
CONFIG = ROOT / "build" / "portable.config"
RULES = {
    "mic_gain_db": ("CT_MIC_GAIN", 0, 37),
    "reference_gain_db": ("CT_REF_GAIN", 0, 37),
    "mic_distance_mm": ("CT_MIC_DISTANCE_MM", 10, 250),
    "single_mic": ("CT_SINGLE_MIC", 0, 1),
}
PRIVATE = ("CT_WIFI_SSID", "CT_WIFI_PASSWORD", "CT_DEVICE_KEY", "CT_SERVER_URL")
RUNTIME_STATS = (
    "CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS=y",
    "CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U64=y",
    "CONFIG_FREERTOS_RUN_TIME_STATS_USING_ESP_TIMER=y",
)
BLANK = "[cleartone]\nssid=\npassword=\nserver_url=\ndevice_key=\nallow_http=0\n"


def profile(path: Path) -> tuple[str, str]:
    """仅采用四个受限数字，输出正规化配置，不把用户的其他文字打进制品。"""
    parser = configparser.ConfigParser(interpolation=None, delimiters=("=",))
    try:
        parser.read_string(path.read_text(encoding="utf-8-sig"))
    except configparser.Error:
        raise ValueError("Malformed audio.ini") from None
    if parser.sections() != ["audio"] or parser.defaults() or set(parser["audio"]) != set(RULES):
        raise ValueError("Unexpected settings. Only the four public audio options are allowed.")
    public, sdk = ["[audio]"], []
    for key, (name, low, high) in RULES.items():
        raw = parser["audio"][key]
        if not raw.isascii() or not raw.isdigit() or len(raw) > 3 or not low <= int(raw) <= high:
            raise ValueError(f"{key} must be {low}..{high}")
        public.append(f"{key}={int(raw)}")
        value = str(int(raw)) if key != "single_mic" else ("y" if int(raw) else "n")
        sdk.append(f"CONFIG_{name}={value}")
    return "\n".join(public) + "\n", "\n".join(sdk) + "\n"


def check_config(path: Path, expected: str):
    """在交叉编译前后校验隔离配置，拒绝把用户的 SDK 配置带入公开镜像。"""
    lines = set(path.read_text(encoding="utf-8").splitlines())
    for name in PRIVATE:
        if f'CONFIG_{name}=""' not in lines or sum(s.startswith(f"CONFIG_{name}=") for s in lines) != 1:
            raise ValueError("Refusing a build with private configuration")
    if "CONFIG_CT_ALLOW_HTTP=y" in lines or 'CONFIG_IDF_TARGET="esp32s3"' not in lines:
        raise ValueError("Unexpected build target or HTTP setting")
    if not lines.issuperset(RUNTIME_STATS):
        raise ValueError("Missing 64-bit runtime statistics or ESP timer")
    for line in expected.splitlines():
        if line not in lines and not (line.endswith("=n") and f"# {line[:-2]} is not set" in lines):
            raise ValueError("Build and audio profile do not match")


def check_image(image: bytes, version: bytes):
    """核对合并镜像内的 ESP-IDF 应用描述符，防止打包旧应用或写到设备配置扇区。"""
    if not 0x610000 + 4096 < len(image) < 0xE10000:
        raise ValueError("Invalid model or device configuration boundary")
    # 固定分区布局下应用从 0x10000 开始，描述符内版本和项目名各占 32 字节。
    app = 0x10000
    if (image[app + 48:app + 80].split(b"\0", 1)[0] != version.strip()
            or image[app + 80:app + 112].split(b"\0", 1)[0] != b"cleartone"):
        raise ValueError("Firmware project or version mismatch")


def build(expected: str):
    """专用构建目录不读取根目录的 menuconfig 文件，重复运行时配置从模板重建。"""
    idf = Path(os.environ["IDF_PATH"])
    defaults = (ROOT / "sdkconfig.defaults").read_text(encoding="utf-8")
    if any(f"CONFIG_{name}=" in defaults for name in (*PRIVATE, "CT_ALLOW_HTTP")):
        raise ValueError("Network settings are forbidden in sdkconfig.defaults")
    CONFIG.parent.mkdir(exist_ok=True)
    CONFIG.write_text(defaults + "\n" + expected, encoding="utf-8")
    subprocess.run([sys.executable, str(idf / "tools/idf.py"), "-B", str(BUILD),
                    "-D", "IDF_TARGET=esp32s3", "-D", f"SDKCONFIG={CONFIG.as_posix()}",
                    "reconfigure"], cwd=ROOT, check=True)
    check_config(CONFIG, expected)
    subprocess.run(["ninja", "-C", str(BUILD), "-j", "4"], check=True)
    check_config(CONFIG, expected)
    for name in ("cleartone.bin", "srmodels/srmodels.bin", "partition_table/partition-table.bin"):
        if not (BUILD / name).stat().st_size:
            raise ValueError(f"Missing component: {name}")
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin",
                    "-o", "merged.bin", "@flash_args"], cwd=BUILD, check=True)


def web():
    """通过锁文件还原刷机工具，所有运行时资源均嵌入离线页面。"""
    npm = shutil.which("npm")
    if not npm:
        raise RuntimeError("Install Node.js and npm or use the Docker build")
    for args in (["ci", "--no-audit", "--no-fund"], ["test"], ["run", "build"]):
        subprocess.run([npm, *args], cwd=ROOT / "flash", check=True)


def pack(public: str):
    """按显式清单打包，网络参数始终从空白常量创建。"""
    files = {
        "VERSION": (ROOT / "VERSION").read_bytes(),
        "merged.bin": (BUILD / "merged.bin").read_bytes(),
        "flash.html": (ROOT / "flash/dist/flash.html").read_bytes(),
        "device.ini": BLANK.encode(),
        "audio.ini": public.encode(),
        "README.md": (ROOT / "docs/flash.md").read_bytes(),
        "README.en.md": (ROOT / "docs/flash.en.md").read_bytes(),
        "LICENSE": (ROOT / "LICENSE").read_bytes(),
        "NOTICE.md": (ROOT / "NOTICE.md").read_bytes(),
        "licenses/web.txt": (ROOT / "flash/dist/NOTICE.txt").read_bytes(),
        "licenses/esp-idf.txt": (Path(os.environ["IDF_PATH"]) / "LICENSE").read_bytes(),
    }
    check_image(files["merged.bin"], files["VERSION"])
    for component in sorted((ROOT / "managed_components").iterdir()):
        if component.is_dir():
            for f in component.iterdir():
                if f.is_file() and f.name.lower().startswith(("license", "notice", "copying")):
                    files[f"licenses/{component.name}/{f.name}"] = f.read_bytes()
    if not any("esp-sr/" in f for f in files) or not any("esp_audio_codec/" in f for f in files):
        raise RuntimeError("Missing required component notices")
    files["SHA256SUMS"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\n"
        for name, data in files.items() if name != "device.ini"
    ).encode()
    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    temp = dist / "cleartone-esp32s3.zip.part"
    with ZipFile(temp, "w", compression=ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    archive_path = dist / "cleartone-esp32s3.zip"
    temp.replace(archive_path)
    digest = hashlib.sha256(archive_path.read_bytes()).hexdigest()
    (dist / "SHA256SUMS").write_bytes(f"{digest}  {archive_path.name}\n".encode("ascii"))


def main():
    """默认完成全部步骤，容器构建时可复用独立的 Node 产物阶段。"""
    parser = argparse.ArgumentParser()
    parser.add_argument("--web-built", action="store_true", help="reuse flash/dist from the Docker build")
    args = parser.parse_args()
    public, expected = profile(ROOT / "config/audio.ini")
    if not args.web_built:
        web()
    build(expected)
    pack(public)
    print("Created dist/cleartone-esp32s3.zip")


if __name__ == "__main__":
    main()
