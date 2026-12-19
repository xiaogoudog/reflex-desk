# 反身性研究台 · 注册登录与微信绑定

## 本机验证登录

使用 Node.js 24。进入 `auth`，执行 `npm install` 和 `npm test`。将 `.env.example` 复制为 `.env.local`（已存在时保留原文件），执行 `npm run dev`，打开 [本机测试入口](http://localhost:8081/)。请使用 localhost 访问，勿将测试端口转发给公网。

测试模式只监听本地回环地址。未填凭据时仅提供配置说明，不提供免登录入口。填好后刷新首页即可加载配置，修改配置会清空会话。登录后展示真实前端，研究采集接口返回 503，不需要运行 C 或接入生产数据库。自动化测试使用模拟身份服务，不会实际发信或发短信。

在 [Logto Cloud](https://cloud.logto.io/) 的开发租户创建名为「反身性研究台 · 测试」的 **Traditional Web** 应用，使用 `client_secret_basic`。

| Logto 应用配置 | 本机测试值 |
| --- | --- |
| Redirect URI | `http://localhost:8081/auth/callback` |
| Post sign-out redirect URI | `http://localhost:8081/` |
| 账号中心返回地址对应的允许来源 | `http://localhost:8081` |

把开发租户的 Endpoint（如 `https://abc.logto.app`，不带路径、末尾斜杠或 `/oidc`）、App ID、App Secret 分别填进 `.env.local` 的 `LOGTO_ENDPOINT`、`LOGTO_ID`、`LOGTO_SECRET`。不要使用生产凭据。密钥只留在本机或部署平台的密钥管理器。不要在聊天、截图、前端、Git 或日志中公开密钥。

## 连接器与登录体验

在同一个开发租户逐项启用，先完成邮箱测试，再启用已就绪的其他渠道。微信和短信服务的密钥只填入对应的 Logto 连接器。

1. **邮箱**　启用 [Logto 内置邮件](https://docs.logto.io/connectors/email-connectors/built-in-email-service)。在注册和登录设置中启用邮箱、注册验证和邮箱验证码登录。使用自己的测试邮箱完成注册、退出和再次登录。
2. **手机**　例如使用[阿里云短信](https://docs.logto.io/integrations/aliyun-sms)。在短信控制台确认签名、验证码模板及授权测试号码，使用只具备必要发信权限的凭据。在 Logto 的短信连接器配置签名、模板编号及用途（Register、SignIn、Generic、ForgotPassword）。开启手机注册验证、验证码登录和频率限制。测试短信可能计费，发送前确认接收号码和费用。
3. **微信**　在[微信开放平台](https://open.weixin.qq.com/)申请网站应用。授权回调域填 Logto 租户域名，如 `abc.logto.app`，不填协议、路径或本机地址。审核后在 [WeChat Web](https://docs.logto.io/integrations/wechat-web) 连接器填写网站应用 AppID 和 AppSecret，启用微信社交登录。在[账号中心](https://docs.logto.io/end-user-flows/account-settings/by-account-center-ui)启用 Account API，允许用户编辑社交身份、邮箱、手机号。
4. **同一账号验证**　先用邮箱登录，添加手机，在「我的账号 → 微信绑定与安全」中关联微信。再分别用手机号、微信登录，检查同一浏览器的测试记录是否一致。不要分别注册三个账号。退出后访问 `/api/collector` 应返回 401。

## 独立服务器部署

生产入口采用 Node 24 和 Logto 的传统 Web 应用。原 C 服务仍可独立离线使用，直接访问它无需登录。

为正式站点另建生产应用，把表中的 `http://localhost:8081` 全部替换为正式 HTTPS 来源，路径和末尾斜杠保持不变。在服务器环境注入 `APP_ORIGIN`（正式 HTTPS 来源，不带末尾斜杠）、`LOGTO_ENDPOINT`、`LOGTO_ID` 和 `LOGTO_SECRET`。从 `auth` 目录执行 `npm start`，生产入口不读取测试文件。仓库根目录另行启动 `make start`，保持 `REFLEX_BIND=127.0.0.1` 和端口 8080。

HTTPS 反向代理将所有路径转给 127.0.0.1:8081，保留 Origin，关闭缓存，限制请求体大小和登录频率，不记录回调查询参数。禁止公网直连 8080 或绕过网关单独提供静态资源。仅运行一个网关进程，内存会话一小时过期，重启需重新登录。

个人记录仍在浏览器，按身份分键，无法跨设备同步。旧数据保留在原离线入口，可手动备份导入。共享设备上的本机用户仍可读取浏览器存储。采集和研究归档由所有登录用户共享，开放注册前请确认允许所有成员操作采集接口。
