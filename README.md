# reflex-desk
反身性研究台 · 美股宏观、产业、公司研究与数据归档

## C11 底层核心库 (`native/`)

项目的核心计算、解析与归档逻辑已使用零外部依赖的标准 C11 重写，位于 `native/` 目录：

- `native/include/reflex_core.h`：统一 C API 头文件
- `native/src/date_util.c`：ISO 日历运算、交易日历（跳过周末）、月度滞后与美式日期解析
- `native/src/sha256.c`：零依赖 FIPS 180-4 SHA-256 哈希实现
- `native/src/text_parser.c`：HTML/XML 清洗、实体解码、RSS、FRED CSV、美债 CSV/XML、OCC 期权 CSV 及云厂商财报表格解析
- `native/src/metrics.c`：同比（YoY）、环比（MoM）、月度差值（delta10）、缩放与历史窗口裁剪
- `native/src/edgar.c`：SEC EDGAR CIK 映射、申报 URL 构造与 XBRL 单季财报推导（累计值相减还原独立单季）
- `native/src/risk_model.c`：正股/期权策略校验（Stock/Call/Put/Collar）、到期损益演算、最大亏损、Brier 校准评分与间隔复习调度
- `native/src/archive.c`：观测值排序、确定性 SHA-256 归档摘要与增量修订对比
- `native/src/cli_main.c`：独立命令行入口（`reflex_core_cli`），供 `server/native-bridge.mjs` 直接调用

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
