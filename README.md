# reflex-desk
反身性研究台 · 美股宏观、产业、公司研究与数据归档

## 运行研究台

`backend/` 是独立的 C11 HTTP 服务。它提供前端静态文件、研究 API、数据采集和 SQLite 归档。`public/` 中的 JavaScript 在浏览器内运行。服务可在 Linux 上独立编译和运行。

在 Debian 12/13 或 Ubuntu 24.04 安装构建依赖，然后在仓库根目录运行以下命令。

```sh
sudo apt-get install build-essential libmicrohttpd-dev libcurl4-openssl-dev libjansson-dev libsqlite3-dev ca-certificates tzdata
make
./build/reflex-server
```

浏览器打开 [http://127.0.0.1:8080](http://127.0.0.1:8080)。`make start` 和 `npm start` 也会启动同一个 C 程序。测试另需 Python 3.9+ 和 Node.js。运行 `make test` 会检查 C 单元测试、前端计算结果的一致性和覆盖全部默认采集任务的 HTTP 集成测试。

| 环境变量 | 默认值 | 用途 |
| --- | --- | --- |
| `REFLEX_BIND` | `127.0.0.1` | HTTP 的 IPv4 监听地址 |
| `REFLEX_PORT` | `8080` | HTTP 端口 |
| `REFLEX_DB` | `reflex.sqlite3` | 归档文件。线上实例应放在持久卷 |
| `REFLEX_SCHEDULE` | `1` | 启动即检查当前轮次，随后按十分钟边界运行。设为 `0` 可仅由接口触发 |
| `REFLEX_SEC_USER_AGENT` | 项目标识与主页 | 线上可填写运营方名称和联系邮箱，供 SEC 等来源识别 |

### 接口与数据

| 接口 | 作用 |
| --- | --- |
| `GET /api/research/{feed}?symbol=AMZN` | 按栏目读取最新数据、来源、统计期、更新时间和回退状态 |
| `GET /api/collector` | 查询跟踪清单、最近一轮、时钟与来源状态。可通过 `runId` 查询指定轮次 |
| `POST /api/collector` | 发送空 JSON 对象开始或接续一轮，之后传入返回的 `runId`；`action=watch` 配合 `symbol`、`active` 更新跟踪清单 |
| `GET /api/archive` | 用 `feed`、`series`、`type` 筛选观察、公告或修订。用返回的 `next` 值作为 `before` 继续翻页 |

数据来自 FRED、美国财政部、美联储、SEC、Amazon IR 和 OCC。上游暂不可用时，API 区分最近成功的缓存、随项目附带的核验快照和当前无数据三种情况。后台按来源与股票代码保存进度。读数与修订在同一个事务内入库，轮次在重启后可以接续。页面中手工录入的投资判断继续保存在原浏览器。

服务启动时使用原有 `drizzle/*.sql` 表结构。已有 SQLite 或 D1 导出数据可先恢复到独立 SQLite 文件，再把 `REFLEX_DB` 指向该文件。迁移前留存原备份。远程部署可将 C 进程置于带 HTTPS 和身份认证的反向代理之后，并保持服务进程运行。GitHub 的源码提交与托管站的部署分别执行。

## C11 底层核心库 (`native/`)

`native/` 提供标准 C11 计算和解析库。服务直接链接这个库。

- `native/include/reflex_core.h`：统一 C API 头文件
- `native/src/date_util.c`：ISO 日历运算、交易日历（跳过周末）、月度滞后与美式日期解析
- `native/src/sha256.c`：零依赖 FIPS 180-4 SHA-256 哈希实现
- `native/src/text_parser.c`：HTML/XML 清洗、实体解码、RSS、FRED CSV、美债 CSV/XML、OCC 期权 CSV 及云厂商财报表格解析
- `native/src/metrics.c`：同比（YoY）、环比（MoM）、月度差值（delta10）、缩放与历史窗口裁剪
- `native/src/edgar.c`：SEC EDGAR CIK 映射、申报 URL 构造与 XBRL 单季财报推导（累计值相减还原独立单季）
- `native/src/risk_model.c`：正股/期权策略校验（Stock/Call/Put/Collar）、到期损益演算、最大亏损、Brier 校准评分与间隔复习调度
- `native/src/archive.c`：观测值排序、确定性 SHA-256 归档摘要与增量修订对比
- `native/src/cli_main.c`：独立命令行入口（`reflex_core_cli`），可独立调用，跨语言测试也使用此命令

### 编译与测试

```bash
cd native
make all
make test
node tests/verify_parity.mjs
```

构建产物位于 `native/build/`：
- `libreflex_core.a`（静态库）
- `libreflex_core.so`（动态链接库）
- `reflex_core_cli`（命令行可执行文件）
