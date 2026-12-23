import { ESPLoader, Transport } from "esptool-js";
import { FlashError, prepare, program } from "./image.js";

const $ = id => document.getElementById(id);
const supported = !!navigator.serial?.requestPort && window.isSecureContext;
const labels = document.querySelectorAll("[data-en]");
for (const node of labels) node.dataset.zh = node.textContent;
const messages = {
  unsupported: ["请在支持 Web Serial 的桌面版 Chrome 或 Edge 中打开。", "Open in desktop Chrome or Edge with Web Serial enabled."],
  select: ["请选择本次写入需要的文件。", "Choose the files to write."],
  checking: ["正在检查文件…", "Checking files…"],
  ready: ["文件格式检查通过。写入期间请勿拔线或关闭页面。", "File checks passed. Stay on this page and keep USB connected."],
  choose: ["请在浏览器中选择开发板串口。", "Choose the board's serial port."],
  connect: ["正在识别芯片与 Flash，请勿断开。", "Checking chip and flash. Keep USB connected."],
  firmware: ["写入固件", "Writing firmware"],
  settings: ["写入配置", "Writing settings"],
  verify: ["正在校验写入结果…", "Verifying flash…"],
  done: ["写入和校验完成。若音箱未启动，请按复位键。", "Write and verification complete. Press reset if the board does not start."],
  canceled: ["已取消，未写入。", "Canceled. Nothing written."],
  iniSize: ["device.ini 应为 1–4095 字节。", "device.ini must be 1–4095 bytes."],
  format: ["检查 UTF-8、首行 [cleartone] 和五个字段，不要加空行或重复字段。", "Check UTF-8, the [cleartone] header and five unique fields. Remove blank lines."],
  ssid: ["ssid 应为 1–32 个 UTF-8 字节。", "ssid must be 1–32 UTF-8 bytes."],
  password: ["password 不能超过 63 个 UTF-8 字节。", "password cannot exceed 63 UTF-8 bytes."],
  key: ["device_key 应为 32–96 位字母、数字、下划线或短横线。", "Use 32–96 letters, digits, underscores or hyphens for device_key."],
  url: ["检查 server_url 协议、主机和端口，去掉路径及尾斜线。HTTP 需 allow_http=1。", "Check server_url scheme, host and port. Remove paths and trailing slashes. HTTP requires allow_http=1."],
  size: ["请使用完整的 merged.bin，镜像不得进入配置区。", "Choose a complete merged.bin that ends before the settings partition."],
  image: ["镜像与 ESP32-S3 16 MB 不符，或缺少应用和模型。", "Expected an ESP32-S3 16 MB image with application and model."],
  chip: ["仅适用支持标准下载模式的 ESP32-S3。已停止。", "Requires ESP32-S3 in standard download mode. Stopped."],
  capacity: ["未检测到 16 MB Flash，已停止。", "16 MB flash not detected. Stopped."],
  layout: ["分区表与本版 ClearTone 不符，已停止。", "Partition table does not match this ClearTone release. Stopped."],
  read: ["无法读取文件，请重新选择。", "Could not read files. Select them again."],
  port: ["无法连接，请检查数据线、串口权限和占用情况，按住 BOOT 并点按复位后重试。", "Cannot connect. Check cable and permissions, close other serial tools, hold BOOT and tap reset before retrying."],
  failed: ["写入或校验失败，请检查连接后重新写入。", "Write or verification failed. Check the cable and retry."],
  reset: ["写入和校验完成，请手动按复位键。", "Verified. Press the reset button to restart."],
  close: ["串口未能正常关闭。请关闭此页后重新连接设备。", "Port did not close cleanly. Close this page and reconnect."]
};

let language = 0;
let files;
let version = 0;
let busy = false;
let status = supported ? "select" : "unsupported";
let failed = false;
let percent = "";

function render() {
  $("warning").textContent = ($("full").checked
    ? ["我已备份并确认板型，允许覆盖原固件、配置和已有数据。", "I backed up the board and checked its model. Overwrite existing firmware, settings and data."]
    : ["我已确认目标板，仅覆盖原有配置。", "I checked the board. Replace its existing settings only."])[language];
  $("settings").disabled = busy || !supported;
  $("lang").disabled = busy;
  $("start").disabled = busy || !supported || !files || !$("confirm").checked;
  $("status").classList.toggle("error", failed);
  $("status").textContent = messages[status][language] + percent;
}

function show(key, error = false, suffix = "") {
  status = key;
  failed = error;
  percent = suffix;
  render();
}

// 模式或文件一旦变化，之前的授权勾选和待写数据都立即失效。
async function select() {
  const selected = ++version;
  files = undefined;
  $("confirm").checked = false;
  $("bar").hidden = true;
  $("imageRow").hidden = $("only").checked;
  const ini = $("ini").files[0];
  const binary = $("full").checked ? $("bin").files[0] : null;
  $("iniSize").textContent = ini ? ini.size + " B" : "";
  $("binSize").textContent = binary ? (binary.size / 1048576).toFixed(2) + " MiB" : "";
  if (!ini || ($("full").checked && !binary)) return show("select");
  show("checking");
  try {
    const prepared = await prepare(ini, binary);
    if (version !== selected) return;
    files = prepared;
    show("ready");
  } catch (error) {
    if (version === selected) show(error instanceof FlashError ? error.message : "read", true);
  }
}

// 在用户点击事件内请求串口权限。屏蔽库日志，防止设备信息和数据进入控制台。
$("start").onclick = async () => {
  if ($("start").disabled) return;
  busy = true;
  show("choose");
  let transport;
  let writing = false;
  try {
    const port = await navigator.serial.requestPort();
    show("connect");
    transport = new Transport(port, false);
    const loader = new ESPLoader({
      transport, baudrate: 460800, enableTracing: false, debugLogging: false,
      terminal: {clean() {}, write() {}, writeLine() {}}
    });
    await program(loader, files, (index, written, total) => {
      writing = true;
      const value = Math.floor(100 * written / total);
      $("bar").hidden = false;
      $("bar").value = value;
      if (written === total) show("verify");
      else show(files[index].address === 0 ? "firmware" : "settings", false, " · " + value + "%");
    });
    show("done");
  } catch (error) {
    if (!transport && error.name === "NotFoundError") show("canceled");
    else show(error instanceof FlashError ? error.message : writing ? "failed" : "port", true);
  } finally {
    if (transport) {
      try {
        await transport.disconnect();
      } catch {
        if (!failed) show("close", true);
      }
    }
    $("bar").hidden = true;
    $("confirm").checked = false;
    busy = false;
    render();
  }
};

$("lang").onclick = () => {
  language = 1 - language;
  document.documentElement.lang = language ? "en" : "zh-CN";
  $("lang").textContent = language ? "中文" : "English";
  $("lang").lang = language ? "zh-CN" : "en";
  for (const node of labels) node.textContent = language ? node.dataset.en : node.dataset.zh;
  render();
};
for (const id of ["bin", "ini", "full", "only"]) $(id).onchange = select;
$("confirm").onchange = render;
window.addEventListener("beforeunload", event => {
  if (busy) {
    event.preventDefault();
    event.returnValue = true;
  }
});
$("confirm").checked = false;
render();
