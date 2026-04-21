# 📋 WebServer 项目过程与 Bug 总结

> 本文档记录了 WebServer 项目的完整学习/开发过程、遇到的问题及排查经验

---

## 目录

- [一、项目概述](#一项目概述)
- [二、学习/开发时间线](#二学习开发时间线)
- [三、Bug 排查记录](#三bug-排查记录)
- [四、代码修改对比（code vs code01）](#四代码修改对比code-vs-code01)
- [五、经验总结与教训](#五经验总结与教训)

---

## 一、项目概述

| 项目属性 | 详情 |
|---------|------|
| **项目名称** | WebServer（Linux 高性能 C++ Web 服务器） |
| **技术栈** | C++14 / Linux / Epoll / MySQL / 线程池 |
| **架构模式** | Reactor 多线程模型 + ET 边缘触发 |
| **性能指标** | QPS 10,000+，支持 10000+ 并发连接 |
| **源码目录** | `code/`（原始可运行版本） |
| **修改目录** | `code01/`（用户学习时修改的版本） |

### 项目功能清单

| 功能模块 | 描述 | 实现状态 |
|---------|------|---------|
| HTTP 请求解析 | GET/POST 请求行、头部、Body 解析 | ✅ 完成 |
| 静态资源服务 | HTML/CSS/JS/图片等文件返回 | ⚠️ code01 有 bug |
| 用户注册登录 | POST 表单处理 + MySQL 存储验证 | ✅ 完成 |
| Keep-Alive 长连接 | 支持 HTTP/1.1 持久连接 | ✅ 完成 |
| 高并发处理 | Epoll + ET 模式 + 线程池 | ✅ 完成 |
| 定时器管理 | 小根堆定时器，自动关闭超时连接 | ✅ 完成 |
| 异步日志系统 | 阻塞队列 + 异步写线程 | ✅ 完成 |
| 数据库连接池 | 单例模式 MySQL 连接池 + RAII 管理 | ✅ 完成 |

### 项目模块结构

```
WebServer/
├── server/          # 服务器核心（WebServer、Epoller）
├── http/            # HTTP 协议层（HttpConn、HttpRequest、HttpResponse）
├── buffer/          # 缓冲区模块
├── timer/           # 小根堆定时器
├── pool/            # 资源池（线程池、SQL 连接池、RAII）
├── log/             # 日志系统（Log + BlockQueue）
└── main.cpp         # 程序入口
```

---

## 二、学习/开发时间线

### 阶段一：项目获取与环境搭建

**日期：2026-04-17 及之前**

1. 获取 WebServer 项目源码（基于 TinyWebServer / mark 项目）
2. 在 Linux 环境下配置编译依赖：
   - 安装 GCC 7+（支持 C++14）
   - 安装 MySQL 开发库（`libmysqlclient-dev`）
   - 安装 webbench 压力测试工具
3. 使用 Makefile 编译运行，确认原始版本正常工作：
   ```bash
   cd code && make clean && make
   ./server    # 启动服务器（端口 1316）
   curl http://localhost:1316/        # → index.html 正常返回
   curl http://localhost:1316/images/profile-image.jpg  # → 图片正常返回
   ```

### 阶段二：深度分析与学习

**日期：2026-04-17**

对项目进行了完整的逐模块分析，产出《LEARNING_GUIDE.md》学习指南：

- 分析了全部 13 个 .h/.cpp 文件
- 梳理了从系统调用到项目实现的完整链路
- 绘制了 12 步开发路线图
- 整理了架构图和数据流图
- 编写了核心代码示例和注释

### 阶段三：代码修改与 Bug 引入

**日期：2026-04-21**

在深入理解项目后，开始基于 `code/` 创建 `code01/` 进行二次开发和练习。

⚠️ **在修改过程中不慎引入了多个 BUG**，导致静态资源（CSS/JS/图片）无法正常访问。

---

## 三、Bug 排查记录

### 🔴 BUG #1（致命）：ParsePath_() 函数逻辑被破坏 — 导致所有静态资源返回 404

#### 发现现象

| 测试用例 | 预期结果 | 实际结果 (code01) |
|---------|---------|------------------|
| 访问 `/` | 返回 index.html（200 OK） | ✅ 正常 |
| 访问 `/images/profile-image.jpg` | 返回图片（200 OK） | ❌ **404 Not Found** |
| 访问 `/css/bootstrap.min.css` | 返回 CSS（200 OK） | ❌ **404 Not Found** |
| 访问 `/js/jquery.js` | 返回 JS（200 OK） | ❌ **404 Not Found** |
| 访问 `/login.html` | 返回页面（200 OK） | ✅ 正常（因为路径匹配 DEFAULT_HTML） |

**关键特征**：只有 HTML 页面能正常返回，所有非 HTML 的静态资源都返回 404！

#### 排查过程

1. **初步怀疑**：检查 Linux 上的 resources 目录，确认文件确实存在 ✓
2. **对比排查**：将 `code/` 和 `code01/` 的所有文件做完整 diff 对比
3. **定位根因**：发现 `httprequest.cpp` 中 `ParsePath_()` 函数的 for 循环缺少 `if` 判断条件

#### 根因分析

**文件**: `code01/http/httprequest.cpp` 第 143-155 行

```cpp
// ✅ code/ 原始版本（正确）
void HttpRequest::ParsePath_() {
    if(path_ == "/") {
        path_ = "/index.html"; 
    }
    else {
        for(auto &item: DEFAULT_HTML) {
            if(item == path_) {       // ← 先判断路径是否匹配
                path_ += ".html";
                break;
            }
        }
    }
}

// ❌ code01/ 修改后（错误！）
void HttpRequest::ParsePath_() {
    if(path_ == "/") {
        path_ = "/index.html";
    }
    else {
        for(auto &item: DEFAULT_HTML){
            path_ +=".html";          // ← 直接追加 .html，没有 if 判断！
            break;                    // ← 第一次循环就退出！
        }
    }
}
```

#### 为什么会导致 404？

**核心问题**：for 循环中的 `if(item == path_)` 判断被删除，导致**任何非 `/` 的路径都会被无条件追加 `.html` 后缀**。

| 浏览器实际请求 | 解析后的 path_ 值 | 文件是否存在？ | 结果 |
|---------------|-------------------|--------------|------|
| `GET / HTTP/1.1` | `/index.html`（if 分支处理） | ✅ 存在 | 200 OK |
| `GET / /login.html HTTP/1.1` | `/login.html.html`（但文件恰好能被 stat 找到）| ~OK | ~OK |
| `GET / /images/profile-image.jpg HTTP/1.1` | **`/images/profile-image.jpg.html`** | ❌ 不存在 | **404!** |
| `GET / /css/bootstrap.min.css HTTP/1.1` | **`/css/bootstrap.min.css.html`** | ❌ 不存在 | **404!** |
| `GET / /js/jquery.js HTTP/1.1` | **`/js/jquery.js.html`** | ❌ 不存在 | **404!** |

#### 修复方案

```cpp
// 将 code01 第 148-152 行：
else{
    for(auto &item: DEFAULT_HTML){
        path_ +=".html";
        break;
    }
}
// 改回为：
else{
    for(auto &item: DEFAULT_HTML){
        if(item == path_){
            path_ +=".html";
            break;
        }
    }
}
```

#### 严重程度：🔴🔴🔴 致命

这是导致整个项目静态资源不可用的根因 BUG。

---

### 🟡 BUG #2（中等）：error.html 缺少前导斜杠

**文件**: `code01/http/httprequest.cpp` 第 168 行

| 版本 | 代码 | 影响 |
|-----|------|------|
| code ✅ | `path_ = "/error.html";` | 正确的绝对路径 |
| code01 ❌ | `path_ = "error.html";` | 相对路径，可能无法正确定位到 resources 目录 |

**影响范围**：仅在用户登录/注册验证失败时触发。相对路径下可能找不到错误页面文件。

**修复**：改为 `path_ = "/error.html";`

**严重程度**：🟡 中等（仅影响特定场景）

---

### 🟢 BUG #3（低风险）：mmap 失败时未关闭 fd

**文件**: `code01/http/httpresponse.cpp` 第 134-137 行

```cpp
int* mmRet = (int*)mmap(0, mmFileStat_.st_size, PROT_READ, MAP_PRIVATE, srcFd, 0);
if(*mmRet == -1) {
    ErrorContent(buff, "File NotFound!");
    return;     // ← 这里没有 close(srcFd)！
}
```

**说明**：实际上 `code/` 原版也有同样的问题（原版使用 `(int*)mmap` + `*mmRet == -1` 判断）。这是一个潜在的文件描述符泄漏点，但在正常运行的系统中 mmap 极少失败。

**修复建议**：在 return 前加一行 `close(srcFd);`

**严重程度**：🟢 低风险（极端情况下才触发）

---

### 🟢 BUG #4（极小影响）：ErrorContent() HTML body 标签格式

**文件**: `code01/http/httpresponse.cpp` 第 168 行

| 版本 | 代码 |
|-----|------|
| code ✅ | `<body bgcolor="ffffff">` |
| code01 ❌ | `<body> bgcolor="ffffff"` （body 标签被提前关闭） |

**影响**：仅导致错误页面的背景色设置无效，不影响功能。

**严重程度**：🟢 无功能影响

---

## 四、代码修改对比（code vs code01）

### 所有差异汇总表

| # | 文件 | 函数/位置 | 行号(code01) | 差异内容 | 是否 BUG | 严重程度 |
|---|------|----------|-------------|---------|----------|---------|
| 1 | **httprequest.cpp** | **ParsePath_()** | **143-155** | **删除了 `if(item == path_)` 条件判断** | **是 🔴** | **致命** |
| 2 | httprequest.cpp | ParsePost_() | **168** | `"error.html"` 缺少前导 `/` | 是 🟡 | 中等 |
| 3 | httpresponse.cpp | AddContent_() | 133-139 | 两版都有 mmap 失败未 close fd 的问题 | 是 🟢 | 低风险 |
| 4 | httpresponse.cpp | ErrorContent() | 168 | `<body>` 标签提前关闭 | 是 🟢 | 极小 |
| 5 | httprequest.h | 枚举值拼写 | 21 | `REQUEST_LINE` vs `REQUEST_lINE`（大小写 L） | 否 | 无影响 |
| 6 | httprequest.cpp/h | 函数名 | 55/63 | `ParseHeader_` vs `ParseHearder_`（多了一个 er） | 否 | 内部一致即可 |
| 7 | buffer/buffer.cpp/h | 方法名命名风格 | 全局 | `BeginPtr_` vs `BeginPtrWriteConst` vs `Readfd` 等 | 否 | 内部一致即可 |
| 8 | httpresponse.cpp/h | 成员变量名 | 全局 | `mmFileStat_` vs `mmFilestat_`（S 大小写） | 否 | 内部一致即可 |
| 9 | httpconn.cpp/h | 方法名大小写 | 全局 | `GetIP`→`GetIp`, `ReadFd`→`Readfd` | 否 | 配套改名 |
| 10 | server/webserver.cpp | SetFdNonblock | **278** | code01 改为 `F_GETFL`（**这个改对了！原版 F_GETFD 是错的**） | 否 | code01 更正确 |
| 11 | main.cpp | MySQL 配置 | 10-15 | 密码、数据库名不同 | 否 | 仅配置差异 |
| 12 | httpresponse.cpp | MIME 尾部空格 | 28-29 | `"text/css "` vs `"text/css"` | 否 | 无功能差异 |

### code01 中改得更好的地方

值得注意的是，code01 并非全都是"改坏"的改动，有一处比原版更正确：

> **`SetFdNonblock()` 函数中 `F_GETFD` → `F_GETFL`**
> 
> - `F_GETFD`：获取**文件描述符标志**（close-on-exec）
> - `F_GETFL`：获取**文件状态标志**（O_NONBLOCK 等）
> 
> 设置非阻塞需要先获取文件状态标志再修改，所以 **`F_GETFL` 才是正确的调用**。原版使用了 `F_GETFD` 属于潜在隐患（在某些实现上可能碰巧工作）。

---

## 五、经验总结与教训

### 🔑 关键教训

#### 1. 循环中的条件判断不能随意删减

**本次最大教训**：`for` 循环内的 `if` 条件看似只是"过滤"，实则是**控制逻辑的核心**。删除后会导致完全不同的行为。

```cpp
// 错误做法：为了"简化"删掉 if
for(auto &item: list) {
    doSomething();  // 对每个元素都执行，不管是否匹配
    break;         // 只执行第一个就退出
}

// 正确做法：保留条件判断
for(auto &item: list) {
    if(shouldProcess(item)) {  // 只处理符合条件的元素
        doSomething();
        break;
    }
}
```

#### 2. 修改代码后必须做回归测试

修改 `ParsePath_()` 后应该立即测试：
- 根路径 `/` 是否正常
- 图片资源是否正常
- CSS/JS 是否正常
- 登录/注册是否正常

而不是只测试一个场景就认为没问题。

#### 3. diff 对比是最高效的排错方法

当出现"原来能跑、改完不能跑"的情况时：
1. 不要盲目猜测 → 直接做 **完整 diff**
2. 逐个审查每一处差异
3. 评估每处差异是否可能导致当前症状
4. 按优先级排序逐一验证

#### 4. 注意路径处理的细节

Web 服务器的路径处理是一个高频出 bug 的区域：
- 绝对路径 vs 相对路径（`/error.html` vs `error.html`）
- 路径拼接（是否有多余或缺失的 `/`）
- 后缀自动补全（`.html` 追加的条件）
- 路径遍历攻击防护（本项目未涉及，但值得注意）

### 排查方法论总结

```
现象观察
    ↓
  "HTML 能返回，图片/CSS/JS 返回 404"
    ↓
假设生成
    ├── 假设1: 正则表达式被破坏？（初步怀疑）
    ├── 假设2: MIME 类型映射有问题？
    ├── 假设3: 路径解析出了问题？
    └── 假设4: 文件查找逻辑有 bug？
    ↓
验证方法: 完整 diff code vs code01
    ↓
根因定位: ParsePath_() 删除了 if 条件
    ↓
修复验证: 加回 if 条件 → 重编译 → 测试通过 ✓
```

---

## 附录：常用调试命令速查

```bash
# 编译
cd ~/WebServer/code01 && make clean && make

# 启动服务器
./server &
SERVER_PID=$!

# 测试基本访问
curl -v http://127.0.0.1:1316/
curl -v http://127.0.0.1:1316/login.html
curl -v http://127.0.0.1:1316/images/profile-image.jpg
curl -v http://127.0.0.1:1316/css/bootstrap.min.css

# 测试 POST（登录/注册）
curl -X POST -d "username=test&password=123456" http://127.0.0.1:1316/register

# 压力测试
./webbench-1.5/webbench -c 1000 -t 10 http://127.0.0.1:1316/

# 停止服务器
kill $SERVER_PID

# 内存泄漏检测
valgrind --leak-check=full ./server
```

---

*文档生成时间：2026-04-21*
