import test from "node:test";
import assert from "node:assert/strict";
import { configSector, prepare, program, verifyImage } from "./image.js";

const encode = value => new TextEncoder().encode(value);
// 测试数据只在内存中生成，避免落盘配置。
const make = (values = {}) => "[cleartone]\n" + Object.entries({
  ssid: "A", password: "", server_url: "https://example.invalid",
  device_key: "_-".repeat(16), allow_http: "0", ...values
}).map(([k, v]) => k + "=" + v).join("\n");

test("UTF-8、BOM、换行、等号与首尾空格按原字节保留，剩余空间全 FF", () => {
  const raw = make({ssid: "音".repeat(10) + "12", password: " = " + "密".repeat(20), device_key: "x".repeat(96)});
  for (const text of [raw, raw + "\n", "\ufeff" + raw.replaceAll("\n", "\r\n") + "\r\n"]) {
    const bytes = encode(text);
    const result = configSector(bytes);
    assert.equal(result.length, 4096);
    assert.deepEqual(result.subarray(0, bytes.length), bytes);
    assert.ok(result.subarray(bytes.length).every(b => b === 255));
  }
});

test("长度、格式及非法编码在授权前拒绝", async () => {
  const valid = make();
  for (const text of [
    "", valid + "\n\n", valid + "\nssid=B", valid.replace("password=", "ssid="),
    valid.replace("ssid=A\n", ""), valid.slice(1), valid + "\r", valid.replace("ssid", "SSID"),
    valid.replace("ssid", "unknown"), " " + valid, valid.replace("A", "A\0"),
    make({ssid:""}), make({ssid:"名".repeat(11)}), make({password:"密".repeat(22)}),
    make({device_key:"a".repeat(31)}), make({device_key:"a".repeat(97)}),
    make({device_key:"a".repeat(32) + "="}), make({allow_http:"true"})
  ]) assert.throws(() => configSector(encode(text)));
  assert.throws(() => configSector(new Uint8Array([...encode(valid), 0xff])), /format/);
  await assert.rejects(prepare({size:4096}), /iniSize/);
  await assert.rejects(prepare(new Blob([valid]), {size:0xe10000}), /size/);
});

test("只接受有效主机、端口与显式允许的明文来源", () => {
  for (const url of ["https://a-b.example:65535", "http://192.0.2.1:1", "https://speaker"]) {
    configSector(encode(make({server_url:url, allow_http:"1"})));
  }
  for (const host of [
    "a/", "a/b", "a#x", "a?x", "user@a", "a:0", "a:65536", "a:", "a..b", "a.",
    "a b", "-a", "a-", "a_b", "a%2eb", "a\\b", "[::1]", "10.1", "01.2.3.4",
    "1.2.3.256", "a".repeat(64), ("a".repeat(60) + ".").repeat(3) + "xyz"
  ]) assert.throws(() => configSector(encode(make({server_url:"https://" + host}))), /url/);
  assert.throws(() => configSector(encode(make({server_url:"http://example.invalid"}))), /url/);
});

// 只构造用于解析的头部和分区表，不包含设备固件或模型。
function fixture() {
  const image = new Uint8Array(0x612000);
  for (const start of [0, 0x10000]) {
    image.set([0xe9, 2, 2, 0x4f], start);
    image[start + 12] = 9;
  }
  image.set(encode("cleartone"), 0x10050);
  image[0x610000] = 1;
  image[0x610000 + 36] = 1;
  image[0x610000 + 72] = 80;
  image.set([0xb0, 0x1f], 0x610000 + 76);
  image.set([0xaa,0x50,0,0,0,0,1,0,0,0,0x60,0,...encode("factory")], 0x8040);
  image.set([0xaa,0x50,1,0x82,0,0,0x61,0,0,0,0x80,0,...encode("model")], 0x8060);
  image.set([0xaa,0x50,1,0x40,0,0,0xe1,0,0,0x10,0,0,...encode("ctconfig")], 0x8080);
  return image;
}

test("合并镜像必须含 S3 引导与应用、模型、独立配置分区", () => {
  const image = fixture();
  verifyImage(image);
  assert.throws(() => verifyImage(image.subarray(0, 0x610000)), /size/);
  assert.throws(() => verifyImage(image.subarray(0, -1)), /size/);
  for (const index of [0, 3, 12, 0x10000, 0x1000c, 0x10050, 0x8066, 0x8083, 0x8086, 0x8089, 0x808c, 0x610000]) {
    const copy = image.slice();
    copy[index] = 0;
    assert.throws(() => verifyImage(copy));
  }
});

test("未识别芯片、容量不符或旧分区表均不会触发写入", async () => {
  const files = await prepare(new Blob([make()]));
  const fake = {
    main() {}, chip: {CHIP_NAME:"ESP32"}, IS_STUB:true,
    detectFlashSize: () => "8MB", readFlash: () => new Uint8Array(4096),
    writeFlash: () => assert.fail("不应写入")
  };
  await assert.rejects(program(fake, files), /chip/);
  fake.chip.CHIP_NAME = "ESP32-S3";
  await assert.rejects(program(fake, files), /capacity/);
  fake.detectFlashSize = () => "16MB";
  await assert.rejects(program(fake, files), /layout/);
});

test("仅更新配置只写一个扇区，完整模式写两段，不全擦；写失败不重启", async () => {
  const image = fixture();
  const ini = new Blob([make()]);
  let reset = 0;
  const fake = {
    main() {}, chip:{CHIP_NAME:"ESP32-S3"}, IS_STUB:true, detectFlashSize: () => "16MB",
    readFlash: (address, size) => image.slice(address, address + size),
    after(mode) { assert.equal(mode, "hard_reset"); reset++; }
  };
  for (const full of [false, true]) {
    const files = await prepare(ini, full ? new Blob([image]) : undefined);
    fake.writeFlash = options => {
      assert.equal(options.eraseAll, false);
      assert.equal(options.compress, true);
      assert.deepEqual(options.fileArray.map(f => f.address), full ? [0, 0xe10000] : [0xe10000]);
      assert.equal(options.fileArray.at(-1).data.length, 4096);
      assert.equal(options.calculateMD5Hash(new Uint8Array()).length, 32);
    };
    await program(fake, files);
    fake.writeFlash = () => { throw new Error("interrupted"); };
    await assert.rejects(program(fake, files), /interrupted/);
  }
  assert.equal(reset, 2);
});
