# ChangeLog

> SmartDNS Pro Max（`feature/geosite` 分支）变更记录。按日期倒序排列。

## 2026-12-03：GHCR 包名改为 `smartdns-pro-max`

- Docker 镜像发布路径从 `ghcr.io/onion83/smartdns` 改为
  `ghcr.io/onion83/smartdns-pro-max`，与仓库名一致。workflow 镜像名拼接处
  （`docker-image` / `docker-publish` 两个 job 的 "Lowercase image name" 步骤）、
  文件头注释与 `ReadMe{,_en}.md` 快速体验章节同步更新。
- **编译环境镜像入 GHCR**：CI 的 `docker-image` job 改为先尝试拉取
  `ghcr.io/<owner>/smartdns-pro-max-builder-base:<arch>`（首次自动构建并推送，
  推送失败不阻塞本次发布），命中后每次 run 省约 5 分钟的 OpenSSL/curl 编译；
  外部用户也可直接 pull 预构建工具链镜像，无需本地安装任何编译依赖。
  `Dockerfile.builder-base` 头注释与 `ReadMe{,_en}.md` 构建章节补充 pull 方法。
- **文档精简**：`ReadMe{,_en}.md` 从约 210 行精简到约 130 行——「特色功能」五个小节
  压缩为每特性一两条要点（保留全部 4 张截图），完整 Docker 构建流程拆分到新文档
  `doc/build{,_en}.md`，README 内容零丢失、全部有落点。
- **配置持久化**：`/etc/smartdns` 加入 VOLUME 列表。首次运行自动灌入镜像内置的
  示例配置，之后 WebUI 中编辑保存的配置全部落在 `smartdns-conf` 卷，升级镜像 /
  重建容器不再丢失；新镜像的新示例不会覆盖已有卷内配置。示例配置的
  `cache-file` 从 `/tmp`（易失）移到 `/smartdns/db/`（随 db 卷持久化）。
  `ReadMe{,_en}.md` 快速体验命令补 `-v smartdns-conf:/etc/smartdns` 并说明
  升级语义。
- 旧包 `ghcr.io/onion83/smartdns`（`261203` 之前的历史 tag）保留在 GHCR，已拉取
  的用户不受影响；新包首次推送后默认 Private，需在 GitHub Packages 设置中手动
  改为 Public（`smartdns-pro-max-builder-base` 同理）。

## 2026-12-03：Docker 构建体系整合 + 发布镜像

### Dockerfile 双架构合一

6 个按架构拆分的 Dockerfile（builder-base/dynamic × amd64/arm64，外加 release-amd64）
合并为 3 个双架构文件，差异点（Rust musl target）用 `TARGETARCH` + `case` 处理：

| 新文件 | 取代 | 用途 |
| --- | --- | --- |
| `Dockerfile.builder-base` | `builder-base-{amd64,arm64}` | 预置编译环境（每架构一次） |
| `Dockerfile.builder` | `dynamic-{amd,arm}64` | 动态链接开发/运行镜像 |
| `Dockerfile.release` | `release-amd64` | 全静态发布镜像 |

- **TARGETARCH 踩坑**：`ARG TARGETARCH=amd64` 带默认值时，buildx 的自动架构注入会失效
  （arm64 构建会去解析 amd64 base 镜像）。修正为不带默认值声明：buildx 按 `--platform`
  自动注入；legacy builder（`DOCKER_BUILDKIT=0`）不会自动设置，必须显式传
  `--build-arg TARGETARCH=amd64|arm64`。全局 ARG 需在 stage 内不带值重新声明才能在
  RUN 中使用。

### 发布镜像（`Dockerfile.release`）

- 全静态编译（`STATIC_DEPS=1 WITH_UI=1 OPTIMIZE_SIZE=1`），单架构 **32.7MB**
- 内置 `examples/conf` 示例配置：主配置装到 `/etc/smartdns/smartdns.conf`，其余装到
  `/etc/smartdns/conf/`（`conf-file conf/*.conf` 基于主配置目录解析）
- 内置 WebUI 静态文件：smartdns-webui `npm run build` 的 `out/` 同步到构建上下文
  `www-out/`（已 gitignore），COPY 到 `/smartdns/www`
- 数据目录 `/smartdns/{data,db,www}` 声明为 VOLUME；EXPOSE 53/udp 53/tcp 6080/tcp；
  ENTRYPOINT `-f -c /etc/smartdns/smartdns.conf`
- 运行层最小化：仅 `ca-certificates`（geosite HTTPS 订阅下载需要 CA 库）+ `libgcc`
  （二进制与插件的 DT_NEEDED）；去掉 `bind-tools`；chmod 移到 builder 阶段避免
  二进制重复进层（55.3MB → 32.7MB）
- 容器实测：WebUI 200、`/api/server/version` 正常、DNS 解析正常、广告域名 NXDOMAIN、
  11 个 geosite 订阅文件首启动全部下载成功

### examples/conf 示例配置

- 新增 `examples/conf/{smartdns.conf,dns-upstream.conf,geosite.conf}`：geosite 分流
  完整示例（11 个订阅源 + geosite-set 分组 + domain-rules），路径适配容器
  （`/smartdns/data`、`/smartdns/db`、`/smartdns/www`）
- CI `build-packages.yml` 两个平台的 UI 包 staging 加入 `examples/conf`（安装为包内
  `smartdns/conf/`）；plain 包不含（配置引用 UI 插件，无插件环境会启动报错）

### 其他

- `ReadMe.md` / `ReadMe_en.md` / `CODEBUDDY.md` / `doc/design-and-history{,_en}.md`
  构建章节同步更新（移除 `Dockerfile.arm64`、`smartdns-dev` 等过时引用）
- **CI 自动发布 GHCR**：`build-packages.yml` 新增 `docker-image`（amd64/arm64 各在
  原生 runner 上构建 base + release 镜像并推送）与 `docker-publish`（合并 multi-arch
  manifest）两个 job，发布 `ghcr.io/onion83/smartdns:{<YYMMDD>,latest}`，凭证用自带
  `GITHUB_TOKEN`（`packages: write`），`publish_ghcr` 输入可跳过发布

## 2026-12-02：geosite 热重载时效修复 + WebUI 保存即生效

### 修复

- **`--check-domain-rule` + 远程 URL 数据源段错误（SIGSEGV）**：CLI 检查模式 DNS 缓存未初始化，
  而 URL 源注册时没有快照旧域名列表，reload 的 diff 恒判「全部新增」→ `dns_cache_flush()`
  解引用未初始化的缓存头导致崩溃。两处修复：`dns_cache_flush()` 增加缓存就绪守卫（与
  `dns_cache_remove_by_suffix` 一致）；URL 源注册时快照缓存文件域名列表（同时消除服务模式下
  WebUI 手动下载/同步下载对同内容文件误清整个 DNS 缓存的问题）。
- **URL 下载失败不重试**：后台下载线程失败时也置 `need_update=1`，reload 清标记并把
  `last_update` 设为当前时间，导致（典型场景：首启动网络/DNS 未就绪）下次重试要等满一个
  interval（最长数小时）。现失败只清 `downloading` 标记，下个周期（5 秒）自动重试直至成功。
- **CLI 检查结果与服务端不一致（全为 default）**：上述两个缺陷的组合——首启动下载失败后
  长时间不重试，CLI 检查时缓存文件缺失、geosite-set 在解析期展开为空集合，所有域名回落
  default 组；服务端因周期重试早已下载成功，故 WebUI 显示正常。
- **本地文件变更检测延迟**（根因）：本地文件的 `last_update` 同时充当「interval 门控
  时间戳」和「mtime/hash 变更检测基准」，`873b456` 在无变化时执行的
  `last_update = time(NULL)` 覆写导致文件修改后最长 5–10 分钟才被检测到，且每
  ~interval 秒出现一次虚假 reload。现拆分为独立字段 `last_check`（门控）与
  `last_update`（基准，本地文件恒为文件 mtime，永不写入墙钟时间）。
- **DNS 缓存掩盖新规则**：reload 此前只清除「被移除域名」的缓存，已缓存的其他域名
  会继续命中旧结果。现 reload 时对比新旧域名列表，内容真有增删时统一
  `dns_cache_flush()`；内容未变化的 reload 不清缓存。
- 日志修正：`reload complete, %d domains added, %d rules removed`（原为
  `domains active`，语义失真）。

### 新功能

- **WebUI 保存即生效**：新增 C 导出函数 `geosite_dat_mark_updated(name)`（置
  `need_update` 并立即 `geosite_reload_rules()`），`PUT /api/config/geosite/file`
  保存成功后直接调用。不经过 interval 门控——`interval=0` 的数据源保存后同样即时生效。
- `interval` 语义收敛：仅控制后台轮询频率（外部编辑检测、URL 订阅更新检查），
  想加快外部修改生效可调小对应 `geosite-dat` 的 `interval`。

### 构建

- builder 镜像（amd64/arm64）补装 `zstd-static`、`brotli-static`：`STATIC_DEPS=1`
  混合链接模式（自定义静态 curl/openssl + musl 动态 libc + dlopen 插件）需要它们的
  静态库，此前缺失导致链接失败。

**涉及文件**：`src/dns_conf/geosite.c`、`src/dns_conf/geosite.h`、
`plugin/smartdns-ui/{build.rs,src/smartdns.rs,src/http_server_api.rs}`、
`Dockerfile.builder-base`（通过 `TARGETARCH` 选择 amd64/arm64）。

## 2026-11-26：域名规则检查器全面升级

本次迭代围绕「域名规则检查器」（CLI `--check-domain-rule` / WebUI 设置页 / 插件 API 三端共用的
诊断工具）展开，涉及主程序（C）、UI 插件（Rust FFI）、WebUI（Next.js）三层。

### 新功能

- **记录类型选择**：检查器支持查询 smartdns 内置的全部记录类型
  （A / AAAA / CNAME / NS / MX / SRV / TXT / SOA / PTR / HTTPS）。
  - C 核心：`dns_conf_resolve_domain_ex()` 增加 `qtype` 参数，参数非法时回落 `DNS_T_A`；
  - 非 IP 类型跳过测速与 response_mode 选路，取第一个成功应答；空 NOERROR 应答报告为
    NODATA（NOERROR）而非「无应答」；
  - smartdns 解码库对非 IP 类型只存原始 wire 字节，新增 `_resolve_parse_wire_answers()`
    直接解析应答报文（含域名压缩解压），将 rdata 转为可读文本（如
    `10 mx.baidu.com`、`dns.baidu.com sa.baidu.com`）；
  - 缓存策略与主解析管线对齐：仅 A / AAAA / HTTPS 参与缓存读写；
  - 三端入口：CLI `--check-record-type`、API `&qtype=MX`（支持类型名与数字）、
    WebUI 搜索栏「记录类型」下拉框（默认 A，快照式联动不变）；
  - HTTPS 记录完整解析 SvcParams，输出与 dig 一致的格式
    （alpn / port / ipv4hint / ipv6hint / dohpath / ech / mandatory）。
- **查询所有服务器**：新增选项强制查询组内全部服务器（含 fallback），结果只读不写缓存。
  CLI `--query-all-servers`、API `&query_all_servers=1`、WebUI 复选框；
  勾选时联动强制勾选并锁定「清除缓存」。
- **清除缓存重查**：CLI `--clear-cache`、API `&clear_cache=1`，先按域名删除缓存条目
  再实时查询；检查器的成功应答会写回共享缓存（含原始响应包），后续检查可正常 HIT。

### 修复

- **缓存测速值溢出（显示近 4 亿 ms）**：测速失败的域名缓存值是 `-10`（0.1ms 单位），
  在 `unsigned int` / Rust `u32` 链路上回绕成 4294967286。整条链路改为有符号
  （`int cache_speed` → Rust `i32`），缓存命中路径对无效值钳位为 0。
- **CLI 清缓存段错误**：`dns_cache_remove_by_suffix()` 在缓存模块未初始化时
  （CLI 检查模式）访问零值链表，增加 `_dns_cache_is_ready()` 守卫。
- **wire 解析器两个 bug**：压缩指针指向问题区 QNAME（offset 12）被误判非法；
  指针跳转后读取位置未推进导致记录类型字段读错。
- **HTTPS 记录只显示优先级**（如 cloudflare.com 显示 "1"）：根目标 `.` 编码为空字符串
  被丢弃，SvcParams 未解析。已完整解析。
- **复制按钮在 HTTP 访问下失效**：`navigator.clipboard` 仅在安全上下文可用，
  非 HTTPS 时降级为 textarea + `document.execCommand("copy")`。

### WebUI 界面调整

- 规则匹配流程：NAMESERVER 动作显示 DNS 出口组，NONE（未命中规则）只显示
  「域名 → 未匹配规则 → 服务器组」，隐藏「动作： NONE」标签；
- 服务器组标签样式统一为 primary outlined，随主题变化；
- 缓存状态：MISS 显示黄色，移除 from group 展示；命中来源统一显示 `cache`；
- 文案：各服务器查询结果、清除缓存、服务器组详情等统一更新，中/德文翻译同步。

### 已知限制

- CAA / DNSKEY 等罕见类型暂未支持（qtype 传入时回落为 A）；
- MX / SRV / TXT 等 rdata 中的压缩指针依赖上游响应不压缩原始包（主流服务器均如此）。
