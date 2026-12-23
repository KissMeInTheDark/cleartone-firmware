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
            config.write_text(blank, encoding="utf-8")
            bundle.check_config(config, sdk)
            for name in bundle.PRIVATE:
                config.write_text(blank.replace(f'CONFIG_{name}=""', f'CONFIG_{name}="invalid"'), encoding="utf-8")
                with self.assertRaises(ValueError):
                    bundle.check_config(config, sdk)
