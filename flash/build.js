import { build } from "esbuild";
import { createHash } from "node:crypto";
import { mkdir, readFile, writeFile } from "node:fs/promises";

const read = async file => (await readFile(file, "utf8")).replaceAll("\r\n", "\n");
const result = await build({
  entryPoints: ["page.js"], bundle: true, platform: "browser", format: "iife",
  target: "chrome100", minify: true, write: false, legalComments: "none",
  metafile: true
});
const script = result.outputFiles[0].text;
const style = await read("style.css");
// 离线成品只能执行本次构建的脚本和样式，拒绝外部资源和联网请求。
const hash = text => createHash("sha256").update(text).digest("base64");
if (Object.values(result.metafile.outputs).some(output => output.imports.length) || /<\/script/i.test(script)) {
  throw new Error("存在未打包资源或非法脚本结束标志");
}
const page = (await read("index.html"))
  .replace("SCRIPT_HASH", hash(script)).replace("STYLE_HASH", hash(style))
  .replace("/* STYLE */", () => style).replace("/* SCRIPT */", () => script);

const notices = ["ClearTone USB · Bundled software / 第三方软件",
  "esptool-js and esp-flasher-stub © Espressif Systems (Shanghai) Co. Ltd. Apache-2.0",
  "https://github.com/espressif/esptool-js\nhttps://github.com/espressif/esp-flasher-stub"];
for (const name of ["esptool-js", "atob-lite", "pako", "@noble/hashes", "esbuild"]) {
  const root = "node_modules/" + name + "/";
  const info = JSON.parse(await read(root + "package.json"));
  notices.push(name + " " + info.version + " · https://registry.npmjs.org/" + name + "/" + info.version,
    await read(root + (name === "atob-lite" || name === "esbuild" ? "LICENSE.md" : "LICENSE")));
}
const zlib = await read("node_modules/pako/lib/zlib/deflate.js");
const notice = zlib.match(/\/\/ \(C\)[\s\S]+?source distribution\./);
if (!notice) throw new Error("缺少 zlib 授权声明");
notices.push("pako · zlib", notice[0]);
await mkdir("dist", { recursive: true });
await writeFile("dist/flash.html", page);
await writeFile("dist/NOTICE.txt", notices.join("\n\n"));
