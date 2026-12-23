import { md5 } from "@noble/hashes/legacy.js";
import { bytesToHex } from "@noble/hashes/utils.js";

const sector = 4096;
const table = 0x8000;
const app = 0x10000;
const model = 0x610000;
const config = 0xe10000;
const encoder = new TextEncoder();

// 错误只返回固定标识，文件内容、路径和串口返回值不得进入界面或控制台。
export class FlashError extends Error {}

function check(ok, reason) {
  if (!ok) throw new FlashError(reason);
}

// 与固件逐字节规则一致，禁止 URL 自动规范化导致的主机或路径变化。
function validOrigin(url, allowHttp) {
  if (url.length > 192) return false;
  const match = /^(https?):\/\/([a-zA-Z0-9.-]+)(?::(\d+))?$/.exec(url);
  if (!match || (match[1] === "http" && !allowHttp)) return false;
  if (match[3] && !(Number(match[3]) >= 1 && Number(match[3]) <= 65535)) return false;
  const labels = match[2].split(".");
  if (/^[0-9.]+$/.test(match[2])) {
    return labels.length === 4 && labels.every(s => /^(0|[1-9]\d{0,2})$/.test(s) && Number(s) <= 255);
  }
  return labels.every(s => s.length > 0 && s.length <= 63 && !s.startsWith("-") && !s.endsWith("-"));
}

// 解析副本，实际写入保留 UTF-8 BOM、换行、等号和首尾空格。
export function configSector(bytes) {
  check(bytes.length > 0 && bytes.length < sector, "iniSize");
  let text;
  try {
    text = new TextDecoder("utf-8", {fatal: true}).decode(bytes);
  } catch {
    throw new FlashError("format");
  }
  const lines = text.split(/\r?\n/);
  if (lines.at(-1) === "") lines.pop();
  check(lines.shift() === "[cleartone]" && lines.length === 5, "format");
  const fields = new Set(["ssid", "password", "server_url", "device_key", "allow_http"]);
  const values = {};
  for (const line of lines) {
    const eq = line.indexOf("=");
    const key = line.slice(0, eq);
    check(eq > 0 && fields.delete(key) && !/[\0\r]/.test(line), "format");
    values[key] = line.slice(eq + 1);
  }
  check(values.ssid && encoder.encode(values.ssid).length <= 32, "ssid");
  check(encoder.encode(values.password).length <= 63, "password");
  check(/^[A-Za-z0-9_-]{32,96}$/.test(values.device_key), "key");
  check(/^[01]$/.test(values.allow_http) && validOrigin(values.server_url, values.allow_http === "1"), "url");
  const data = new Uint8Array(sector).fill(0xff);
  data.set(bytes);
  return data;
}

// 核对 ESP-IDF 分区表的名称、类型、偏移、长度和标志，拒绝相同芯片上的其他布局。
function verifyTable(data) {
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const partitions = [
    ["factory", 0, 0, app, model - app],
    ["model", 1, 0x82, model, config - model],
    ["ctconfig", 1, 0x40, config, sector]
  ];
  for (const [index, [name, type, sub, offset, size]] of partitions.entries()) {
    const p = (index + 2) * 32;
    check(data.length >= p + 32 && view.getUint16(p, true) === 0x50aa &&
      data[p + 2] === type && data[p + 3] === sub &&
      view.getUint32(p + 4, true) === offset && view.getUint32(p + 8, true) === size &&
      new TextDecoder().decode(data.subarray(p + 12, p + 28)).replace(/\0+$/, "") === name &&
      view.getUint32(p + 28, true) === 0, "layout");
  }
}

export function verifyImage(bytes) {
  check(bytes.length > model + sector && bytes.length < config, "size");
  for (const start of [0, app]) {
    check(bytes[start] === 0xe9 && bytes[start + 1] > 0 && bytes[start + 1] <= 16 &&
      bytes[start + 12] === 9 && bytes[start + 13] === 0, "image");
  }
  // ESP-IDF 应用描述符提供项目名，过滤相同芯片上的其他固件。
  check(bytes[3] >> 4 === 4 &&
    new TextDecoder().decode(bytes.subarray(app + 80, app + 90)) === "cleartone\0", "image");
  verifyTable(bytes.subarray(table, table + sector));
  // 按 ESP-SR 的 pack_model.py 检查每个文件的末尾，拒绝模型包被截断的合并镜像。
  const data = new DataView(bytes.buffer, bytes.byteOffset + model, bytes.length - model);
  const count = data.getUint32(0, true);
  check(count > 0, "image");
  let pos = 4;
  for (let i = 0; i < count; i++) {
    check(pos + 36 <= data.byteLength, "size");
    const files = data.getUint32(pos + 32, true);
    pos += 36;
    check(files > 0 && pos + files * 40 <= data.byteLength, "size");
    for (let j = 0; j < files; j++, pos += 40) {
      const offset = data.getUint32(pos + 32, true);
      const size = data.getUint32(pos + 36, true);
      check(offset >= pos + 40 && size > 0 && offset + size <= data.byteLength, "size");
    }
  }
}

// 在授权串口之前检查文件大小，避免读入异常大的本地文件。
export async function prepare(ini, binary) {
  check(ini.size > 0 && ini.size < sector, "iniSize");
  const data = configSector(new Uint8Array(await ini.arrayBuffer()));
  const files = [{address: config, data}];
  if (binary) {
    check(binary.size > model + sector && binary.size < config, "size");
    const bytes = new Uint8Array(await binary.arrayBuffer());
    verifyImage(bytes);
    files.unshift({address: 0, data: bytes});
  }
  return files;
}

// 只用芯片协议支持的校验和核实传输结果，不用它判断来源可信性。
export async function program(loader, files, reportProgress) {
  await loader.main();
  check(loader.chip?.CHIP_NAME === "ESP32-S3" && !loader.secureDownloadMode && loader.IS_STUB, "chip");
  check(await loader.detectFlashSize() === "16MB", "capacity");
  if (files.length === 1) verifyTable(await loader.readFlash(table, sector));
  // 压缩协议按原始长度擦写，避免未压缩路径按串口块大小向上补齐。
  await loader.writeFlash({
    fileArray: files, eraseAll: false, compress: true,
    flashSize: "keep", flashMode: "keep", flashFreq: "keep",
    calculateMD5Hash: bytes => bytesToHex(md5(bytes)), reportProgress
  });
  try {
    await loader.after("hard_reset");
  } catch {
    throw new FlashError("reset");
  }
}
