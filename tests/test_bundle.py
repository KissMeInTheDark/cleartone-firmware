"""验证公开配置与本地设备凭据之间的边界。"""

import tempfile
from pathlib import Path
import unittest

from tools import bundle


class BundleTest(unittest.TestCase):
    def test_public_parameters(self):
        """确认公开音频配置确实传入 SDK，额外网络配置和超界值一律终止。"""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "audio.ini"
            text = (bundle.ROOT / "config/audio.ini").read_text(encoding="utf-8")
            path.write_text(text, encoding="utf-8")
            public, sdk = bundle.profile(path)
            self.assertIn("CONFIG_CT_MIC_GAIN=", sdk)
            self.assertNotIn("password", public)
            for bad in (public + "ssid=forbidden\n", public.replace("mic_gain_db=", "mic_gain_db=99"),
                        public + "[other]\n", public + "password=\n"):
                path.write_text(bad, encoding="utf-8")
                with self.assertRaises(ValueError):
                    bundle.profile(path)

    def test_reject_private_build(self):
        """打包前同时核验 SDK 目标、音频配置与四个空白网络字段。"""
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / "sdkconfig"
            _, sdk = bundle.profile(bundle.ROOT / "config/audio.ini")
            blank = 'CONFIG_IDF_TARGET="esp32s3"\n' + sdk
            blank += "".join(f'CONFIG_{name}=""\n' for name in bundle.PRIVATE)
            for missing in bundle.RUNTIME_STATS:
                config.write_text(blank + "\n".join(s for s in bundle.RUNTIME_STATS if s != missing), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "runtime statistics"):
                    bundle.check_config(config, sdk)
            blank += "\n".join(bundle.RUNTIME_STATS) + "\n"
            config.write_text(blank, encoding="utf-8")
            bundle.check_config(config, sdk)
            for name in bundle.PRIVATE:
                config.write_text(blank.replace(f'CONFIG_{name}=""', f'CONFIG_{name}="invalid"'), encoding="utf-8")
                with self.assertRaises(ValueError):
                    bundle.check_config(config, sdk)

    def test_image_matches_release(self):
        """版本、项目名或合并边界不符时，阻止生成刷机包。"""
        version = b"1.2.3\n"
        image = bytearray(0x610000 + 4097)
        image[0x10030:0x10035] = version.strip()
        image[0x10050:0x10059] = b"cleartone"
        bundle.check_image(image, version)
        with self.assertRaises(ValueError):
            bundle.check_image(image, b"1.2.4")
        with self.assertRaises(ValueError):
            bundle.check_image(image[:-1], version)
        image[0x10050] = 0
        with self.assertRaises(ValueError):
            bundle.check_image(image, version)
