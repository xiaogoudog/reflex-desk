# 注册登录与微信绑定

生产入口采用 Node 24 和 Logto 的传统 Web 应用。原 C 服务仍可独立离线使用，直接访问它无需登录。

1. 创建 Logto Traditional Web 应用，使用 client_secret_basic。假设站点为 https://desk.example，登录回调填 https://desk.example/auth/callback，退出回调填 https://desk.example/，允许来源加入 https://desk.example。
2. 配置邮件和短信连接器，在登录体验中开启注册、邮箱和手机验证码登录，开启注册验证和验证码频率限制。在社交连接器中配置 WeChat Web，将控制台显示的回调地址登记到微信开放平台网站应用。开启账号中心与 Account API，允许用户编辑邮箱、手机号、社交身份。先用邮箱或手机登录，再从「我的账号 → 微信绑定与安全」关联微信，避免独立注册两个账号。
3. 从环境注入 APP_ORIGIN=https://desk.example、LOGTO_ENDPOINT=https://你的租户域名（两者均不带末尾斜杠）、LOGTO_ID 和 LOGTO_SECRET。密钥仅存服务端。进入 auth 目录执行 npm install、npm test 和 npm start。仓库根目录另行启动 make start，保持 REFLEX_BIND=127.0.0.1 和端口 8080。
4. HTTPS 反向代理将所有路径转给 127.0.0.1:8081，保留 Origin，关闭缓存，限制请求体大小和登录频率，不记录回调查询参数。禁止公网直连 8080 或绕过网关单独提供静态资源。仅运行一个网关进程，内存会话一小时过期，重启需重新登录。
5. 上线前分别用邮箱和手机号收码注册，绑定微信后扫码登录，确认记录一致。退出后确认 /api/collector 返回 401，再用另一账号检查工作台记录分离。

个人记录仍在浏览器，按身份分键，无法跨设备同步。旧数据保留在原离线入口，可手动备份导入。共享设备上的本机用户仍可读取浏览器存储。采集和研究归档由所有登录用户共享，开放注册前请确认允许所有成员操作采集接口。

[账号中心](https://docs.logto.io/end-user-flows/account-settings/by-account-center-ui) · [微信网站应用](https://docs.logto.io/integrations/wechat-web)
