# 参与开发 / Contributing

每次修改先写清要改善哪个体验、如何测量和怎样回退。每个提交聚焦一个能独立审查的改动，说明原因、行为变化、已测与未测范围。不要提交本机 `sdkconfig`、构建目录、私有音频、测试地址、密钥或设备标识。

在支持 C++17 的环境从项目根目录运行全部纯逻辑测试。随后执行 README 的空白构建。修改板级或声学逻辑时按[现场矩阵](docs/progress.md)补充实测证据。工作流只验证构建与主机逻辑。

~~~sh
set -e
for src in tests/*_test.cpp; do
  c++ -std=c++17 -O2 -Wall -Wextra -Werror "$src" -o /tmp/cleartone-test
  /tmp/cleartone-test
done
idf.py set-target esp32s3
idf.py build
~~~

为保留本地设备参数，建议在干净的检出中执行基线构建。音频实时线程禁止阻塞网络请求。修改协议时说明服务端对应版本，附上变更前后断网、切歌和暂停测试结果。回退先在独立目录构建上一个已验证提交，核对分区与模型再操作开发板。

Keep each commit small and reversible. Describe the goal, behavior, tests and evidence gaps. Run the commands above in a clean checkout to keep device settings separate. Do not commit local configuration, binaries, identifiers, credentials, URLs or recordings. Keep network I/O out of real-time tasks. Document matching server revisions for protocol changes. Include [hardware evidence](docs/progress.en.md) when available. Rebuild a known-good revision separately and verify partition and model compatibility before rollback.
