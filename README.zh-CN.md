# OneKVM RDP

基于 FreeRDP 3.24.2 的 RDP 服务插件，提供 H.264 视频、AAC 音频和键鼠控制，
同时允许一个客户端连接。没有音频输入时，视频和键鼠仍可使用。

先设置独立的 RDP 用户名、密码和绑定地址，再启用插件。默认端口为 3389，
默认只监听本机回环地址；局域网访问需选择相应接口。连接使用 TLS，首次连接需
信任设备生成的证书。RDP 账号独立于 Web UI 账号。

客户端必须支持 RDP 图形流水线的 AVC420/H.264；连接前将设备视频编码设为
H.264。音频只使用 AAC-LC，需要 Windows 8 或更新版本的 RDP 音频通道及
可用音频输入。不提供剪贴板、磁盘、打印机或麦克风重定向。

FreeRDP 客户端示例（交互输入密码）：

```sh
xfreerdp3 /v:设备地址:3389 /u:onekvm /sec:tls /gfx:AVC420 /cert:tofu
```

服务使用 TLS 登录，不支持 NLA/CredSSP。要求 NLA 的客户端需允许 TLS；
Windows 的 `.rdp` 文件可设置 `enablecredsspsupport:i:0`。

Core 需包含 `onekvm-core/docs/protocol-audio-v1.md` 所述的 PCM/AAC/Opus
媒体接口。构建和许可说明见 [README.md](README.md)。
