# ChangeLog

> SmartDNS Pro Max（`feature/geosite` 分支）变更记录。按日期倒序排列。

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
`Dockerfile.builder-base-{amd64,arm64}`。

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
