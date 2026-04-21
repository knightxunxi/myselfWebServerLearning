# 🚀 Linux 高性能 WebServer 项目实战学习指南

> 从系统调用到项目实现，手把手教你构建 QPS 10000+ 的高性能 Web 服务器

---

## 目录

- [阶段一：前置知识储备](#阶段一前置知识储备)
- [阶段二：需求分析与设计](#阶段二需求分析与设计)
- [阶段三：项目架构设计](#阶段三项目架构设计)
- [阶段四：分模块开发实现](#阶段四分模块开发实现)
- [阶段五：集成测试与优化](#阶段五集成测试与优化)
- [附录：常用 Linux 系统调用速查表](#附录常用-linux-系统调用速查表)

---

## 阶段一：前置知识储备

### 1.1 必须掌握的 C++ 基础

| 知识点 | 重要度 | 学习资源 |
|--------|--------|----------|
| **C++11/14 新特性** | ⭐⭐⭐⭐⭐ | 智能指针、lambda、auto、move语义、右值引用 |
| **STL 容器** | ⭐⭐⭐⭐⭐ | vector, unordered_map, queue, string |
| **多线程编程** | ⭐⭐⭐⭐⭐ | thread, mutex, condition_variable, atomic |
| **面向对象设计** | ⭐⭐⭐⭐ | 封装、继承、单例模式、RAII |
| **模板编程** | ⭐⭐⭐ | 模板函数、完美转发、可变参数模板 |

#### 关键代码模式预习

```cpp
// ====== 智能指针 ======
std::unique_ptr<HeapTimer> timer_(new HeapTimer());   // 独占所有权
std::shared_ptr<Pool> pool_ = std::make_shared<Pool>(); // 共享所有权

// ====== Lambda 表达式 ======
threadpool_->AddTask(std::bind(&WebServer::OnRead_, this, client));
// 或使用 lambda: [](Args... args) { /* ... */ }

// ====== 完美转发（线程池 AddTask）=====
template<class F>
void AddTask(F&& task) {
    {
        std::lock_guard<std::mutex> locker(pool_->mtx);
        pool_->tasks.emplace(std::forward<F>(task));  // 完美转发
    }
    pool_->cond.notify_one();
}

// ====== 单例模式 ======
static Log* Instance() {
    static Log instance;   // C++11 线程安全的局部静态变量
    return &instance;
}

// ====== RAII 资源获取即初始化 ======
class SqlConnRAII {
public:
    SqlConnRAII(MYSQL** sql, SqlConnPool* pool) {
        *sql = pool->GetConn();  // 构造时获取资源
        pool_ = pool;
        sql_ = *sql;
    }
    ~SqlConnRAII() {
        pool_->FreeConn(sql_);  // 析构时自动释放资源
    }
};
```

### 1.2 必须理解的 Linux 系统概念

#### 📌 文件描述符（File Descriptor）
```c
int fd = socket(AF_INET, SOCK_STREAM, 0);  // fd 是非负整数，内核用来标识打开的文件
// 0 = stdin, 1 = stdout, 2 = stderr
// 每个进程默认最多打开 1024 个 fd（可通过 ulimit -n 调整）
```

#### 📌 五种 I/O 模型对比

```
┌─────────────────────────────────────────────────────────────┐
│                    I/O 模型演进路径                           │
├──────────┬──────────────┬──────────┬────────────────────────┤
│ 模型      │ 阻塞行为       │ 效率     │ 适用场景               │
├──────────┼──────────────┼──────────┼────────────────────────┤
│ 阻塞I/O   │ 等待数据+拷贝  │ 低       │ 简单场景，连接数少        │
│ 非阻塞I/O │ 轮询(忙等待)   │ 中低      │ 少量连接                │
│ I/O复用   │ 阻塞在select   │ 高       ★│ 本项目核心！高并发首选     │
│ 信号驱动I/O│ 信号通知      │ 中       │ 特殊场景                │
│ 异步I/O   │ 内核完成通知   │ 最高      │ Linux AIO (较少使用)     │
└──────────┴──────────────┴──────────┴────────────────────────┘
```

#### 📌 Epoll 核心三函数（本项目灵魂）

```c
#include <sys/epoll.h>

// 1️⃣ 创建 epoll 实例
int epoll_create(int size);          // 返回 epoll fd
// 或用新接口：
int epoll_create1(int flags);        // flags=EPOLL_CLOEXEC

// 2️⃣ 注册/修改/删除事件
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event);
// op: EPOLL_CTL_ADD(添加), EPOLL_CTL_MOD(修改), EPOLL_CTL_DEL(删除)

// event 结构体：
struct epoll_event {
    uint32_t events;   // 事件类型
    epoll_data_t data; // 用户数据（通常存 fd）
};

// 关键事件类型：
EPOLLIN   = 可读事件（包括对端关闭连接）
EPOLLOUT  = 可写事件
EPOLLET   = 边缘触发（Edge Triggered）★本项目使用
EPOLLONESHOT = 只触发一次，避免多线程竞争
EPOLLRDHUP = 对端关闭连接或半关闭

// 3️⃣ 等待事件
int epoll_wait(int epfd, struct epoll_event *events,
               int maxevents, int timeout);
// 返回就绪的事件数量
// timeout: -1=阻塞等待, 0=立即返回, >0=超时毫秒数
```

#### 📌 ET vs LT 触发模式（关键！）

```
LT (Level Triggered，水平触发) — 默认模式
├── 只要缓冲区有数据，就会一直触发
├── 编程简单，不容易丢失事件
└── 可能重复触发同一事件（效率较低）

ET (Edge Triggered，边缘触发) ★ 本项目使用
├── 只有状态变化时才触发（无→有 / 有→无）
├── 必须一次性读完/写完所有数据（配合非阻塞 + 循环）
└── 效率高，减少系统调用次数

ET 模式下的正确读写方式：
while(true) {
    int n = read(fd, buf, sizeof(buf));
    if(n > 0) { /* 处理数据 */ }
    else if(n == -1 && errno == EAGAIN) { break; }  // 读完了
    else if(n == 0) { /* 对端关闭 */ break; }
    else { /* 错误 */ break; }
}
```

#### 📌 Socket API 全流程

```c
// ====== 服务端 Socket 创建流程 ======
int sockfd = socket(AF_INET, SOCK_STREAM, 0);           // 1. 创建 socket

// 设置 SO_REUSEADDR（端口复用，避免 TIME_WAIT 占用端口）
int optval = 1;
setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

// 绑定地址
struct sockaddr_in addr;
addr.sin_family = AF_INET;
addr.sin_addr.s_addr = htonl(INADDR_ANY);  // 监听所有网卡
addr.sin_port = htons(port);              // 主机字节序 → 网络字节序
bind(sockfd, (struct sockaddr*)&addr, sizeof(addr));

listen(sockfd, SOMAXCONN);                 // 3. 开始监听

// 接受连接
int clientfd = accept(sockfd, (struct sockaddr*)&client_addr, &len);

// 读写数据
read(clientfd, buffer, size);             // 读取请求数据
write(clientfd, response, size);          // 发送响应数据

close(clientfd);                          // 关闭连接
```

#### 📌 mmap 内存映射（高效文件传输）

```c
#include <sys/mman.h>

// 传统方式：read + write（需要两次数据拷贝）
// read(fd, buf, size);  →  内核空间 → 用户空间
// write(fd, buf, size); →  用户空间 → 内核空间 → 网卡

// mmap 方式：零拷贝（直接映射到用户空间）
struct stat filestat;
stat(filename, &filestat);                        // 获取文件信息

int fd = open(filename, O_RDONLY);
char* mmFile = (char*)mmap(nullptr, filestat.st_size, 
                           PROT_READ, MAP_PRIVATE, fd, 0);
// 现在 mmFile 直接指向文件内容，无需 read 拷贝！

write(clientfd, mmFile, filestat.st_size);         // 发送给客户端

munmap(mmFile, filestat.st_size);                  // 解除映射
close(fd);
```

### 1.3 HTTP 协议基础

#### HTTP 请求报文格式
```
GET /index.html HTTP/1.1\r\n         ← 请求行（方法 + URI + 版本）
Host: localhost:1316\r\n              ← 请求头（键值对）
Connection: keep-alive\r\n
User-Agent: Mozilla/5.0\r\n
\r空行                                 ← 头部结束标记
（GET请求没有Body）                      ← 请求体（POST有）
```

#### POST 请求示例
```
POST /login HTTP/1.1\r\n
Content-Type: application/x-www-form-urlencoded\r\n
Content-Length: 19\r\n
\r\n
username=admin&password=123456
```

#### HTTP 响应报文格式
```
HTTP/1.1 200 OK\r\n                   ← 状态行（版本 + 状态码 + 描述）
Content-Length: 1024\r\n              ← 响应头
Content-Type: text/html\r\n
Connection: keep-alive\r\n
\r空行
<html>...</html>                       ← 响应体
```

#### 常见状态码
| 状态码 | 含义 | 使用场景 |
|--------|------|---------|
| 200 OK | 成功 | 正常响应 |
| 400 Bad Request | 错误请求 | 请求格式错误 |
| 403 Forbidden | 禁止访问 | 无权限 |
| 404 Not Found | 未找到 | 资源不存在 |
| 500 Internal Error | 内部错误 | 服务器异常 |

### 1.4 MySQL C API 基础

```c
#include <mysql/mysql.h>

// 初始化连接
MYSQL* conn = mysql_init(NULL);

// 连接数据库
conn = mysql_real_connect(conn, "localhost", "root", "password", 
                         "dbname", 3306, NULL, 0);

// 执行查询
mysql_query(conn, "SELECT * FROM user");

// 获取结果
MYSQL_RES* result = mysql_store_result(conn);
MYSQL_ROW row;
while((row = mysql_fetch_row(result))) {
    printf("username: %s, password: %s\n", row[0], row[1]);
}

// 释放结果
mysql_free_result(result);
mysql_close(conn);
```

---

## 阶段二：需求分析与设计

### 2.1 功能需求清单

#### 核心功能（必须实现）

| # | 需求 | 描述 | 优先级 |
|---|------|------|--------|
| F1 | TCP 连接管理 | 接受客户端连接，维护连接生命周期 | P0 |
| F2 | HTTP 请求解析 | 解析 GET/POST 请求的 method/path/version/headers/body | P0 |
| F3 | 静态资源服务 | 返回 HTML/CSS/JS/图片等静态文件 | P0 |
| F4 | 用户注册登录 | POST 请求处理 + MySQL 存储 | P0 |
| F5 | Keep-Alive | 支持长连接，减少连接开销 | P0 |
| F6 | 高并发处理 | 支持 1000+ 并发连接 | P0 |

#### 进阶功能（增强体验）

| # | 需求 | 描述 | 优先级 |
|---|------|------|--------|
| F7 | 定时器 | 自动关闭非活动连接（防止资源泄漏） | P1 |
| F8 | 日志系统 | 记录服务器运行状态，支持异步写入 | P1 |
| F9 | 数据库连接池 | 复用数据库连接，提高性能 | P1 |
| F10 | 配置化 | 支持命令行/配置文件参数 | P2 |

### 2.2 非功能需求

| 维度 | 指标 | 目标值 |
|------|------|--------|
| **性能** | QPS | ≥ 10,000 |
| **并发** | 同时连接数 | ≥ 10,000 |
| **延迟** | 平均响应时间 | ≤ 10ms |
| **可靠性** | 无内存泄漏 | Valgrind 检测通过 |
| **可移植性** | 操作系统 | Linux (推荐 Ubuntu 18+) |
| **编译环境** | 标准 | C++14 / GCC 7+ |

### 2.3 用例图

```
                    ┌─────────────┐
                    │   用户/浏览器  │
                    └──────┬──────┘
                           │ HTTP请求
              ┌────────────┼────────────┐
              ▼            ▼            ▼
     ┌──────────┐  ┌──────────┐  ┌──────────┐
     │ 访问首页   │  │ 注册账号   │  │ 登录系统   │
     │ GET /     │  │ POST/reg │  │ POST/log │
     └─────┬────┘  └─────┬────┘  └─────┬────┘
           │             │             │
           └─────────────┼─────────────┘
                         ▼
              ┌─────────────────────┐
              │     WebServer       │
              │ ┌─────────────────┐ │
              │ │ HTTP解析引擎     │ │
              │ │ 静态资源服务器   │ │
              │ │ 用户认证模块     │ │
              │ │ 定时器(连接管理) │ │
              │ │ 日志系统         │ │
              │ │ 数据库连接池     │ │
              │ │ Epoll+线程池     │ │
              │ └─────────────────┘ │
              └─────────┬───────────┘
                        │ SQL查询
                        ▼
              ┌─────────────────┐
              │    MySQL 数据库   │
              │  ┌───────────┐  │
              │  │ user 表    │  │
              │  └───────────┘  │
              └─────────────────┘
```

### 2.4 技术选型与理由

| 技术点 | 选型 | 为什么选它？ |
|--------|------|-------------|
| I/O 多路复用 | **Epoll** | Linux 下最高效，O(1)复杂度，适合大量并发 |
| 触发模式 | **ET（边缘触发）** | 减少事件触发次数，配合非阻塞I/O达到最高效率 |
| 线程模型 | **Reactor + 固定大小线程池** | 避免频繁创建销毁线程，任务队列解耦 |
| 定时器 | **小根堆** | O(log n) 插入/删除，比时间轮更灵活 |
| 缓冲区 | **vector<char> + 双指针** | 连续内存，自动扩容，缓存友好 |
| 日志 | **阻塞队列 + 异步写线程** | 不阻塞业务线程 |
| 数据库 | **连接池 + RAII** | 复用连接，自动释放，防泄漏 |
| 文件传输 | **mmap 内存映射** | 零拷贝，减少内核态/用户态切换 |

---

## 阶段三：项目架构设计

### 3.1 目录结构规划

```
my_webserver/
├── code/                     # 源代码目录
│   ├── main.cpp              # 程序入口
│   ├── server/               # 服务器核心
│   │   ├── webserver.h       # WebServer 类声明
│   │   ├── webserver.cpp     # WebServer 类实现
│   │   ├── epoller.h         # Epoll 封装类
│   │   └── epoller.cpp
│   ├── http/                 # HTTP 模块
│   │   ├── httpconn.h        # HTTP 连接封装
│   │   ├── httpconn.cpp
│   │   ├── httprequest.h     # 请求解析器
│   │   ├── httprequest.cpp
│   │   ├── httpresponse.h    # 响应生成器
│   │   └── httpresponse.cpp
│   ├── buffer/               # 缓冲区模块
│   │   ├── buffer.h
│   │   └── buffer.cpp
│   ├── timer/                # 定时器模块
│   │   └── heaptimer.h
│   ├── pool/                 # 资源池模块
│   │   ├── threadpool.h      # 线程池
│   │   ├── sqlconnpool.h     # 数据库连接池
│   │   ├── sqlconnpool.cpp
│   │   └── sqlconnRAII.h     # RAII 连接管理
│   ├── log/                  # 日志模块
│   │   ├── log.h
│   │   ├── log.cpp
│   │   └── blockqueue.h      # 阻塞队列
│   └── config/               # 配置模块（可选）
│       └── config.h
├── resources/                # 静态资源目录
│   ├── index.html            # 首页
│   ├── login.html            # 登录页
│   ├── register.html         # 注册页
│   ├── welcome.html          # 欢迎/注册成功页
│   ├── error.html            # 错误页
│   ├── image/                # 图片资源
│   ├── js/                   # JavaScript 文件
│   └── css/                  # CSS 样式文件
├── test/                     # 测试目录
│   └── test.cpp
├── Makefile                  # 构建脚本
├── readme.md                 # 项目说明
└── LICENSE                   # 许可证
```

### 3.2 类图（核心关系）

```
┌──────────────┐       owns        ┌──────────────┐
│   WebServer   │◄──────────────────│   Epoller    │
│──────────────│                    │──────────────│
│ -port_       │                    │ -epollFd_    │
│ -timeoutMS_  │                    ├──────────────┤
│ -timer_      │◄──unique_ptr──┐   │ AddFd()      │
│ -threadpool_ │◄──unique_ptr─┤   │ ModFd()      │
│ -epoller_    │◄──unique_ptr─┤   │ DelFd()      │
│ -users_      │map<int,HttpConn>  │ Wait()       │
├──────────────┤               │   └──────────────┘
│ Start()      │               │
│ InitSocket() │               │   ┌──────────────┐
│ DealListen() │               └───│  HeapTimer    │
│ DealRead()   │                   │──────────────│
│ DealWrite()  │                   │ -heap_ (vector)
│ OnRead()     │                   │ -ref_  (map)  │
│ OnWrite()    │                   ├──────────────┤
│ OnProcess()  │                   │ add()        │
│ CloseConn()  │                   │ adjust()     │
└──────────────┘                   │ tick()       │
                                   │ GetNextTick()│
┌──────────────┐  uses             └──────────────┘
│   HttpConn    │──────────────────┐
│──────────────│                   │
│ -fd_         │    ┌──────────────┼──────────────┐
│ -readBuff_   │───►│  HttpRequest  │  HttpResponse │
│ -writeBuff_  │    │──────────────│  │────────────│
│ -request_    │    │ parse()      │  │ MakeResponse()
│ -response_   │    │ path()       │  │ ErrorContent()
├──────────────┤    │ method()     │  │ File()/FileLen()
│ init()       │    │ IsKeepAlive()│  │ Code()       │
│ read()       │    ├──────────────┤  ├────────────┤
│ write()      │    │ 状态机解析    │  │ mmap传输文件   │
│ process()    │    │ 正则匹配      │  │ MIME类型识别  │
│ Close()      │    └──────────────┘  │ 状态码处理    │
└──────────────┘                      └──────────────┘

┌──────────────┐  ┌──────────────┐  ┌──────────────┐
│  ThreadPool  │  │ SqlConnPool  │  │     Log      │
│──────────────│  │──────────────│  │──────────────│
│ 单例? 否     │  │ 单例! 是     │  │ 单例! 是     │
│ AddTask()    │  │ GetConn()    │  │ init()       │
│ (模板函数)    │  │ FreeConn()   │  │ write()      │
└──────────────┘  │ Init()       │  │ flush()      │
                 │ ClosePool()   │  │ (异步写入)     │
                 └──────┬───────┘  └──────────────┘
                        │ owns
                 ┌──────▼───────┐
                 │SqlConnRAII   │
                 │──────────────│
                 │ 构造获取连接   │
                 │ 析构归还连接   │
                 └──────────────┘
```

### 3.3 核心数据流

```
客户端发起HTTP请求
        │
        ▼
┌─────────────────────────────────────────────────────────┐
│  Epoll Wait 发现 EPOLLIN 事件                            │
│       │                                                 │
│       ▼                                                 │
│  DealRead() → 投递到线程池                                │
│       │                                                 │
│       ▼                                                 │
│  OnRead() → client->read() → 数据读入 readBuffer         │
│       │                                                 │
│       ▼                                                 │
│  OnProcess()                                            │
│       │                                                 │
│       ├──► HttpRequest::parse(readBuffer)                │
│       │       │                                         │
│       │       ├── 解析请求行 (method/path/version)        │
│       │       ├── 解析头部 (headers)                     │
│       │       ├── 解析体部 (body，POST时)                │
│       │       └── POST时验证用户 (UserVerify→MySQL)       │
│       │                                                 │
│       └──► HttpResponse::MakeResponse(writeBuffer)       │
│               │                                         │
│               ├── 状态码判断                             │
│               ├── 静态资源 → mmap映射文件                 │
│               └── 生成完整HTTP响应                       │
│                                                         │
│  → 修改 epoll 监听为 EPOLLOUT                            │
└─────────────────────────────────────────────────────────┘
        │
        ▼
┌─────────────────────────────────────────────────────────┐
│  Epoll Wait 发现 EPOLLOUT 事件                           │
│       │                                                 │
│       ▼                                                 │
│  DealWrite() → 投递到线程池                               │
│       │                                                 │
│       ▼                                                 │
│  OnWrite() → client->write() → writeBuffer发送给客户端    │
│       │                                                 │
│       ├── 发送完毕 + KeepAlive → 继续监听 EPOLLIN         │
│       └── 发送完毕/出错 → CloseConn() → 关闭连接          │
└─────────────────────────────────────────────────────────┘
```

### 3.4 线程模型详解

```
                    主线程 (Event Loop)
                    ┌─────────────────┐
                    │  epoll_wait()   │
                    │  循环等待事件    │
                    └────────┬────────┘
                             │ 有事件到达
                    ┌────────▼────────┐
                    │  分发事件        │
                    │  读事件→DealRead │
                    │  写事件→DealWrite│
                    └────────┬────────┘
                             │ 投递任务
                             ▼
              ┌──────────────────────────┐
              │      ThreadPool          │
              │  ┌─────┐ ┌─────┐ ┌─────┐ │
              │  │Thread│ │Thread│ │Thread│ │
              │  │  1   │ │  2   │ │ ...  │ │
              │  └──┬──┘ └──┬──┘ └──┬──┘ │
              │     │       │       │    │
              │     ▼       ▼       ▼    │
              │  从任务队列取出并执行     │
              │  (OnRead/OnProcess/     │
              │   OnWrite)               │
              └──────────────────────────┘
              
关键点：
1. 主线程只负责 I/O 事件检测和分发（不做业务逻辑）
2. 业务逻辑（读写数据、HTTP解析）全部在线程池中执行
3. EPOLLONESHOT 保证同一个 fd 同一时间只被一个线程处理
4. 线程池固定大小（如6个线程），避免无限创建
```

---

## 阶段四：分模块开发实现

### 📋 开发顺序建议（由底向上，逐层构建）

```
第1步: Buffer 缓冲区        ← 最基础的数据结构，其他模块都依赖它
第2步: BlockQueue 阻塞队列   ← 日志系统依赖它
第3步: Log 日志系统         ← 后续调试必备工具
第4步: Epoller Epoll封装     ← 服务器核心基础
第5: HeapTimer 定时器       ← 连接管理
第6: ThreadPool 线程池      ← 并发处理
第7: HttpRequest 解析器     ← HTTP协议层
第8: HttpResponse 响应器     ← HTTP协议层  
第9: HttpConn 连接封装       ← 整合HTTP模块
第10: SqlConnPool + RAII    ← 数据库支持
第11: WebServer 主逻辑       ← 整合所有模块
第12: main.cpp 入口 + 测试    ← 启动验证
```

---

### 第1步：实现 Buffer 缓冲区

**目标**：封装一个自动增长的读写缓冲区

**文件**：`code/buffer/buffer.h` 和 `code/buffer/buffer.cpp`

**核心原理图**：
```
┌──────────────────────────────────────────────────┐
│                  vector<char> buffer_             │
│                                                   │
│  ┌──────────────────────────────────────────┐    │
│  │ 已读数据  │   可读数据   │    可写空间     │    │
│  │ (废弃)     │ ←readPos_→  │  ←writePos_→   │    │
│  └──────────────────────────────────────────┘    │
│  ↑            ↑            ↑                     │
│ BeginPtr_   readPos_     writePos_               │
│                                                   │
│  PrependableBytes()  ReadableBytes()  WritableBytes()
│     (前部空闲)        (待读取长度)      (剩余可写)   │
└──────────────────────────────────────────────────┘
```

**动手练习**：自己实现以下接口

```cpp
// ====== buffer.h ======
#ifndef BUFFER_H
#define BUFFER_H

#include <cstring>
#include <iostream>
#include <unistd.h>
#include <sys/uio.h>
#include <vector>
#include <atomic>
#include <cassert>

class Buffer {
public:
    Buffer(int initBuffSize = 1024);
    ~Buffer() = default;

    // TODO 1: 实现容量查询
    size_t WritableBytes() const;        // 可写字节数 = size_ - writePos_
    size_t ReadableBytes() const;         // 可读字节数 = writePos_ - readPos_
    size_t PrependableBytes() const;      // 前部可回收字节数 = readPos_

    // TODO 2: 实现指针操作
    const char* Peek() const;             // 返回当前读取位置
    void EnsureWriteable(size_t len);     // 确保有足够空间（不够则扩容）
    void HasWritten(size_t len);          // 写入后移动写指针
    
    // TODO 3: 实现数据取出
    void Retrieve(size_t len);            // 取出指定长度（移动读指针）
    void RetrieveUntil(const char* end);  // 取出到指定位置
    void RetrieveAll();                   // 重置读写指针
    std::string RetrieveAllToStr();       // 全部取出转为字符串

    // TODO 4: 实现数据追加
    const char* BeginWriteConst() const;
    char* BeginWrite();
    void Append(const std::string& str);
    void Append(const char* str, size_t len);
    void Append(const Buffer& buff);

    // TODO 5: 实现 FD 读写（核心难点）
    ssize_t ReadFd(int fd, int* Errno);   // 从socket读到buffer
    ssize_t WriteFd(int fd, int* Errno);  // 将buffer写到socket

private:
    char* BeginPtr_();
    const char* BeginPtr_() const;
    void MakeSpace_(size_t len);          // 腾出空间的内部实现

    std::vector<char> buffer_;
    std::atomic<std::size_t> readPos_;
    std::atomic<std::size_t> writePos_;
};

#endif
```

**关键提示**：

```cpp
// ReadFd 的核心技巧：使用 readv 分散读
// 先把数据写到 buffer 剩余空间 + 栈上临时空间
ssize_t Buffer::ReadFd(int fd, int* Errno) {
    char buff[65535];  // 栈上的临时缓冲区
    struct iovec iov[2];
    
    iov[0].iov_base = BeginWrite();           // buffer 的可写区域
    iov[0].iov_len = WritableBytes();
    iov[1].iov_base = buff;                   // 临时缓冲区
    iov[1].iov_len = sizeof(buff);
    
    const ssize_t len = readv(fd, iov, 2);    // 一次系统调用分散读到两处
    if(len < 0) { *Errno = errno; return -1; }
    else if(static_cast<size_t>(len) <= WritableBytes()) {
        HasWritten(len);  // 全部写入了 buffer
    } else {
        // buffer 装不下，剩余的在 buff 里，再 Append 进去
        writePos_ = buffer_.size();
        Append(buff, len - WritableBytes());
    }
    return len;
}
```

**自测方法**：写简单的 main 函数测试 Append、Retrieve、ReadFd/WriteFd 是否正确。

---

### 第2步：实现 BlockQueue 阻塞队列

**目标**：线程安全的生产者-消费者队列，用于日志系统的异步写入

**文件**：`code/log/blockqueue.h`

```cpp
// ====== blockqueue.h ======
#ifndef BLOCKQUEUE_H
#define BLOCKQUEUE_H

#include <mutex>
#include <deque>
#include <condition_variable>
#include <sys/time.h>

template<class T>
class BlockDeque {
public:
    explicit BlockDeque(size_t MaxCap = 1000);
    ~BlockDeque();

    void clear();                          // 清空队列
    bool empty();                          // 是否为空
    bool full();                           // 是否已满
    size_t size();                         // 当前大小
    size_t capacity();                     // 最大容量

    // TODO: 实现生产者操作
    void push_back(const T& item);         // 队尾插入
    void push_front(const T& item);        // 队头插入

    // TODO: 实现消费者操作（阻塞等待）
    T pop_front();                         // 取出队头元素
    T pop_back();                          // 取出队尾元素

    void flush();                          // 唤醒所有等待线程
    void Close();                          // 关闭队列

private:
    std::mutex mtx_;
    std::deque<T> deq_;
    size_t capacity_;                      // 最大容量
    bool isClose_;

    // 条件变量：生产者满了等待 / 消费者空了等待
    std::condition_variable condProducer_;
    std::condition_variable condConsumer_;
};

#endif
```

**关键实现思路**：
- `push_back` 时如果队列已满，`condProducer_.wait()` 等待消费者腾出空间
- `pop_front` 时如果队列为空，`condConsumer_.wait()` 等待生产者放入数据
- 每次 push/pop 后都要 `notify_one()` 唤醒对方

---

### 第3步：实现 Log 日志系统

**目标**：支持同步/异步两种模式的日志系统

**文件**：`code/log/log.h` 和 `code/log/log.cpp`

**核心设计**：
```
同步模式:  write() → 直接 fwrite 到文件
                    （简单，但会阻塞调用线程）

异步模式:  write() → 放入阻塞队列 → 异步线程取出 → fwrite 到文件
                    （不阻塞主线程，高性能）
```

**关键接口**：
```cpp
class Log {
public:
    // 初始化: level=日志级别(0debug/1info/2warn/3error),
    //         path=日志目录, suffix=文件后缀, maxQueueCap=队列容量
    //         maxQueueCap=0 → 同步模式; >0 → 异步模式
    void init(int level, const char* path="./log", 
              const char* suffix=".log", int maxQueueCapacity=1024);

    static Log* Instance();               // 单例
    static void FlushLogThread();         // 异步写线程入口
    void write(int level, const char *format, ...);  // 写入日志
    void flush();                         // 刷新缓冲区

private:
    void AsyncWrite_();                   // 异步写入（消费队列）
    void AppendLogLevelTitle_(int level); // 追加日志级别标签

    // 成员变量
    Buffer buff_;                         // 当前行的缓冲区
    int level_;                           // 日志级别过滤
    bool isAsync_;                        // 是否异步
    FILE* fp_;                            // 日志文件句柄
    std::unique_ptr<BlockDeque<std::string>> deque_;  // 异步队列
    std::unique_ptr<std::thread> writeThread_;        // 写线程
    std::mutex mtx_;                      // 文件写入锁
};
```

**宏定义简化使用**：
```cpp
#define LOG_DEBUG(format, ...) \
    do { if(log->IsOpen() && log->GetLevel()<=0) log->write(0, format, ##__VA_ARGS__); } while(0);
#define LOG_INFO(format, ...)  \
    do { if(log->IsOpen() && log->GetLevel()<=1) log->write(1, format, ##__VA_ARGS__); } while(0);
#define LOG_WARN(format, ...)  \
    do { if(log->IsOpen() && log->GetLevel()<=2) log->write(2, format, ##__VA_ARGS__); } while(0);
#define LOG_ERROR(format, ...) \
    do { if(log->IsOpen() && log->GetLevel()<=3) log->write(3, format, ##__VA_ARGS__); } while(0);
```

---

### 第4步：实现 Epoller 封装

**目标**：封装 epoll 的三个系统调用，提供简洁接口

**文件**：`code/server/epoller.h` 和 `code/server/epoller.cpp`

```cpp
// ====== epoller.h ======
#ifndef EPOLLER_H
#define EPOLLER_H

#include <sys/epoll.h>
#include <vector>

class Epoller {
public:
    explicit Epoller(int maxEvent = 1024);
    ~Epoller();

    // TODO: 封装 epoll_ctl 三种操作
    bool AddFd(int fd, uint32_t events);       // 添加fd及关注的事件
    bool ModFd(int fd, uint32_t events);       // 修改fd关注的事件
    bool DelFd(int fd);                        // 移除fd

    // TODO: 封装 epoll_wait
    int Wait(int timeoutMs = -1);              // 等待事件返回

    // TODO: 获取事件的 fd 和 events
    int GetEventFd(size_t i) const;            // 获取第i个事件的fd
    uint32_t GetEvents(size_t i) const;        // 获取第i个事件类型

private:
    int epollFd_;                              // epoll 文件描述符
    std::vector<struct epoll_event> events_;    // 存放就绪事件数组
};

#endif
```

**实现要点**：
```cpp
bool Epoller::AddFd(int fd, uint32_t events) {
    if(fd < 0) return false;
    epoll_event ev = {0};
    ev.data.fd = fd;
    ev.events = events;
    return 0 == epoll_ctl(epollFd_, EPOLL_CTL_ADD, fd, &ev);
}

int Epoller::Wait(int timeoutMs) {
    // epoll_wait 返回就绪事件数量
    // events_.data() 是预分配的空间存放结果
    return epoll_wait(epollFd_, &events_[0], static_cast<int>(events_.size()), timeoutMs);
}
```

---

### 第5步：实现 HeapTimer 小根堆定时器

**目标**：基于小根堆管理定时任务，自动关闭超时连接

**文件**：`code/timer/heaptimer.h`

**核心数据结构**：
```
小根堆（vector 存储完全二叉树）
         ┌───┐
         │ t1 │ expires=100  (最早到期，堆顶)
         └─┬─┘
        ┌──┴──┐
     ┌──▼┐  ┌──▼┐
     │t2 │  │t3 │  expires=300  expires=500
     └───┘  └───┘

ref_ map: { fd → 在 heap_ 中的索引位置 }
  用于 O(1) 快速定位某个连接对应的定时器节点
```

```cpp
typedef std::function<void()> TimeoutCallBack;
typedef std::chrono::high_resolution_clock Clock;
typedef std::chrono::milliseconds MS;
typedef Clock::time_point TimeStamp;

struct TimerNode {
    int id;              // 文件描述符
    TimeStamp expires;   // 过期时间点
    TimeoutCallBack cb;  // 超时回调（通常是关闭连接）
    bool operator<(const TimerNode& t) { return expires < t.expires; }
};

class HeapTimer {
public:
    HeapTimer();
    ~HeapTimer();

    void add(int id, int timeOutMS, const TimeoutCallBack& cb);  // 添加定时器
    void adjust(int id, int newExpiresMS);  // 调整超时时间（刷新活跃连接）
    void doWork(int id);     // 执行指定id的回调并移除
    void tick();             // 处理所有过期节点
    int GetNextTick();       // 获取距离最近过期的毫秒数（给 epoll_wait 用）
    void clear();            // 清空所有

private:
    void del_(size_t i);     // 删除指定位置的节点
    void siftup_(size_t i);  // 上浮调整
    bool siftdown_(size_t index, size_t n);  // 下沉调整
    void SwapNode_(size_t i, size_t j);      // 交换两个节点

    std::vector<TimerNode> heap_;              // 小根堆
    std::unordered_map<int, size_t> ref_;      // fd → 堆索引的映射
};
```

**核心算法提示**：

```cpp
// 上浮：节点比父节点小时往上换
void HeapTimer::siftup_(size_t i) {
    while(i > 0) {
        size_t parent = (i - 1) / 2;
        if(heap_[parent] < heap_[i]) break;  // 父节点更小，满足堆性质
        SwapNode_(i, parent);
        i = parent;
    }
}

// 下沉：节点比子节点大时往下换
bool HeapTimer::siftdown_(size_t index, size_t n) {
    size_t i = index;
    size_t j = 2 * i + 1;  // 左子节点
    while(j < n) {
        if(j + 1 < n && heap_[j+1] < heap_[j]) j++;  // 找较小的子节点
        if(heap_[i] < heap_[j]) break;  // 比子节点都小，满足堆性质
        SwapNode_(i, j);
        i = j;
        j = 2 * i + 1;
    }
    return i > index;
}
```

---

### 第6步：实现 ThreadPool 线程池

**目标**：固定大小的线程池，接受任意可调用对象作为任务

**文件**：`code/pool/threadpool.h`

```cpp
class ThreadPool {
public:
    explicit ThreadPool(size_t threadCount = 8);

    template<class F>
    void AddTask(F&& task);   // 提交任务（模板，支持 lambda/bind/函数指针）

    ~ThreadPool();

private:
    struct Pool {
        std::mutex mtx;                              // 任务队列互斥锁
        std::condition_variable cond;                // 条件变量（有空任务时唤醒）
        bool isClosed;                               // 线程池关闭标志
        std::queue<std::function<void()>> tasks;      // 任务队列
    };
    std::shared_ptr<Pool> pool_;
};
```

**构造函数中的线程创建**：
```cpp
explicit ThreadPool(size_t threadCount = 8) 
    : pool_(std::make_shared<Pool>()) {
    for(size_t i = 0; i < threadCount; i++) {
        std::thread([pool = pool_] {           // 用值捕获 shared_ptr
            std::unique_lock<std::mutex> locker(pool->mtx);
            while(true) {
                if(!pool->tasks.empty()) {
                    auto task = std::move(pool->tasks.front());
                    pool->tasks.pop();
                    locker.unlock();            // 执行任务时释放锁
                    task();                     // 执行任务
                    locker.lock();              // 执行完重新获取锁
                } 
                else if(pool->isClosed) break;  // 线程池关闭则退出
                else pool->cond.wait(locker);   // 队列空则等待
            }
        }).detach();                   // 分离线程，自行运行
    }
}
```

---

### 第7步：实现 HTTP Request 解析器

**目标**：用正则表达式 + 状态机解析 HTTP 请求

**文件**：`code/http/httprequest.h` 和 `code/http/httprequest.cpp`

**状态机转换图**：
```
        ┌──────────────┐
        │ REQUEST_LINE │ ← 初始状态：解析 "GET /index.html HTTP/1.1"
        └──────┬───────┘
               │ 遇到 \r\n
               ▼
        ┌──────────────┐
        │   HEADERS    │ ← 解析 "Host: xxx\r\n" 一行一行直到遇到空行
        └──────┬───────┘
               │ 遇到空行 (\r\n\r\n)
               ▼
        ┌──────────────┐  (只有 POST 方法才进入此状态)
        │     BODY     │ ← 解析请求体 "user=admin&pwd=123"
        └──────┬───────┘
               │ 读取完成
               ▼
        ┌──────────────┐
        │    FINISH    │ ← 解析完成，可以生成响应了
        └──────────────┘
```

**正则表达式（核心！）**：
```cpp
// 请求行正则：捕获 method, path, version
// 匹配示例: "GET /index.html HTTP/1.1"
static const std::regex PATTERN_REQUEST(
    "^([^ ]*) ([^ ]*) HTTP/(1\\.[01])$");

// 头部正则：捕获 key-value
// 匹配示例: "Connection: keep-alive"
static const std::regex PATTERN_HEADER(
    "^([^:]*): ?(.*)$");
```

**parse() 主流程**：
```cpp
bool HttpRequest::parse(Buffer& buff) {
    const char CRLF[] = "\r\n";
    while(buff.ReadableBytes() > 0 && state_ != FINISH) {
        // 从 buffer 中取出一行（以 \r\n 结尾）
        const char* lineEnd = search(buff.Peek(), buff.BeginWriteConst(), 
                                      CRLF, CRLF + 2);
        std::line(buff.Peek(), lineEnd);
        
        switch(state_) {
            case REQUEST_LINE:
                if(!ParseRequestLine_(line)) { return false; }
                ParsePath_();              // 解析路径（处理默认页、登录/注册）
                break;
            case HEADERS:
                ParseHeader_(line);
                if(buff.ReadableBytes() <= 2) { state_ = BODY; }  // 空行了，进入BODY
                break;
            case BODY:
                ParseBody_(line);
                break;
            default:
                break;
        }
        if(lineEnd == buff.BeginWriteConst()) { break; }  // 数据不完整，等下一次
        buff.RetrieveUntil(lineEnd + 2);  // 跳过 \r\n
    }
    return state_ == FINISH;
}
```

**POST 处理与用户验证**：
```cpp
void HttpRequest::ParsePost_() {
    if(method_ == "POST" && header_["Content-Type"] == "application/x-www-form-urlencoded") {
        ParseFromUrlencoded_();   // URL解码 body
        
        if(DEFAULT_HTML_TAG.count(path_)) {
            // 登录或注册请求 → 验证用户
            int tag = DEFAULT_HTML_TAG.at(path_);
            bool isLogin = (tag == 1);  // 1=登录, 2=注册
            
            if(UserVerify(post_["username"], post_["password"], isLogin)) {
                path_ = "/welcome.html";   // 验证成功
            } else {
                path_ = "/error.html";     // 验证失败
            }
        }
    }
}

// MySQL 用户验证
bool HttpRequest::UserVerify(const string& name, const string& pwd, bool isLogin) {
    // RAII 获取数据库连接
    MYSQL* sql = nullptr;
    SqlConnRAII mysqlRAII(&sql, SqlConnPool::Instance());
    
    // 查询/插入用户...
}
```

---

### 第8步：实现 HTTP Response 响应器

**目标**：根据请求生成完整的 HTTP 响应（含状态行、头部、body）

**文件**：`code/http/httpresponse.h` 和 `code/http/httpresponse.cpp`

**MIME 类型映射**：
```cpp
static const std::unordered_map<string, string> SUFFIX_TYPE = {
    {".html",  "text/html"},
    {".css",   "text/css"},
    {".js",    "application/javascript"},
    {".jpg",   "image/jpeg"},
    {".png",   "image/png"},
    {".ico",   "image/x-icon"},
    {".gif",   "image/gif"},
    // ...
};
```

**MakeResponse 流程**：
```cpp
void HttpResponse::MakeResponse(Buffer& buff) {
    // 1. 判断请求的资源是否存在
    if(stat((srcDir_ + path_).c_str(), &mmFileStat_) < 0 || S_ISDIR(mmFileStat_.st_mode)) {
        code_ = 404;
        ErrorHtml_();          // 设置错误页面路径
        return;
    }
    else if(!(mmFileStat_.st_mode & S_IROTH)) {
        code_ = 403;           // 无权限
        ErrorHtml_();
        return;
    }
    
    // 2. 成功：mmap 映射文件
    int fd = open((srcDir_ + path_).c_str(), O_RDONLY);
    mmFile_ = (char*)mmap(0, mmFileStat_.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    code_ = 200;
    
    // 3. 生成响应报文
    AddStateLine_(buff);       // "HTTP/1.1 200 OK\r\n"
    AddHeader_(buff);          // Content-Length, Content-Type, Connection
    AddContent_(buff);         // 文件内容
}
```

---

### 第9步：实现 HttpConn 连接封装

**目标**：将 request/response/buffer 组合成单个连接的完整生命周期

**文件**：`code/http/httpconn.h` 和 `code/http/httpconn.cpp`

**init() 初始化流程**：
```cpp
void HttpConn::init(int sockFd, const sockaddr_in& addr) {
    fd_ = sockFd;
    addr_ = addr;
    
    // 重置缓冲区
    readBuff_.RetrieveAll();
    writeBuff_.RetrieveAll();
    
    // 初始化请求和响应
    request_.Init();
    response_.Init(srcDir, request_.path(), false);
    
    // 设置非阻塞
    int flag = fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL, 0) | O_NONBLOCK);
    
    // 统计连接数（原子操作）
    userCount++;
    isClose_ = false;
}
```

**process() 核心——串联解析和响应**：
```cpp
bool HttpConn::process() {
    request_.Init();
    
    if(readBuff_.ReadableBytes() <= 0) {
        return false;  // 没有数据可读
    }
    else if(request_.parse(readBuff_)) {   // ★ 解析 HTTP 请求
        response_.Init(srcDir, request_.path(),
                       request_.IsKeepAlive(), 200);
    } else {
        response_.Init(srcDir, request_.path(), false, 400);
    }
    
    response_.MakeResponse(writeBuff_);    // ★ 生成响应
    
    // 响应头部已经在 writeBuff_ 中了
    // 文件内容通过 iov 发送
    iov_[0].iov_base = const_cast<char*>(writeBuff_.Peek());
    iov_[0].iov_len = writeBuff_.ReadableBytes();
    iovCnt_ = 1;
    
    if(response_.FileLen() > 0 && response_.File()) {
        iov_[1].iov_base = response_.File();
        iov_[1].iov_len = response_.FileLen();
        iovCnt_ = 2;  // 两部分：响应头 + 文件内容
    }
    
    return true;
}
```

**write() —— 使用 writev 聚集发送**：
```cpp
ssize_t HttpConn::write(int* saveErrno) {
    ssize_t len = -1;
    do {
        len = writev(fd_, iov_, iovCnt_);   // 一次调用发送两部分
        if(len < 0) {
            *saveErrno = errno;
            return -1;
        }
        
        // 更新已发送的位置
        size_t haveWritten = 0;
        int i = 0;
        while(i < iovCnt_ && haveWritten <= (size_t)len) {
            size_t lenToWrite = std::min(iov_[i].iov_len, (size_t)(len - haveWritten));
            iov_[i].iov_base = (uint8_t*)iov_[i].iov_base + lenToWrite;
            iov_[i].iov_len -= lenToWrite;
            haveWritten += lenToWrite;
            if(iov_[i].iov_len == 0) i++;
        }
        iovCnt_ = i;  // 更新剩余的 iov 数量
    } while(ToWriteBytes() > 0);  // 没发完继续发
    return len;
}
```

---

### 第10步：实现 SqlConnPool 数据库连接池

**目标**：单例模式的 MySQL 连接池，预创建连接，复用减少开销

**文件**：
- `code/pool/sqlconnpool.h` 和 `code/pool/sqlconnpool.cpp`
- `code/pool/sqlconnRAII.h`

**SqlConnPool 核心设计**：
```cpp
class SqlConnPool {
public:
    static SqlConnPool* Instance();   // 单例获取

    MYSQL* GetConn();                 // 获取连接（信号量P操作）
    void FreeConn(MYSQL* conn);       // 归还连接
    int GetFreeConnCount();           // 查看空闲连接数

    // 初始化：预创建 connSize 个连接
    void Init(const char* host, int port,
              const char* user, const char* pwd,
              const char* dbName, int connSize);

    void ClosePool();                 // 关闭所有连接

private:
    SqlConnPool();                    // 构造函数私有
    ~SqlConnPool();

    int MAX_CONN_;                    // 最大连接数
    std::queue<MYSQL*> connQue_;      // 连接队列
    std::mutex mtx_;                  // 队列互斥锁
    sem_t semId_;                     // 信号量（记录可用连接数）
};
```

**GetConn/FreeConn 实现**：
```cpp
MYSQL* SqlConnPool::GetConn() {
    sem_wait(&semId_);       // P操作：没有可用连接则阻塞等待
    lock_guard<mutex> locker(mtx_);
    MYSQL* sql = connQue_.front();
    connQue_.pop();
    return sql;
}

void SqlConnPool::FreeConn(MYSQL* conn) {
    lock_guard<mutex> locker(mtx_);
    connQue_.push(conn);
    sem_post(&semId_);       // V操作：释放一个连接信号
}
```

**SqlConnRAII（关键！自动化连接释放）**：
```cpp
class SqlConnRAII {
public:
    SqlConnRAII(MYSQL** sql, SqlConnPool* pool) {
        *sql = pool->GetConn();   // 构造时获取连接
        pool_ = pool;
        sql_ = *sql;
    }
    ~SqlConnRAII() {
        pool_->FreeConn(sql_);    // 析构时自动归还连接！！！
    }
private:
    MYSQL* sql_;
    SqlConnPool* pool_;
};

// 使用方式（不用担心忘记释放连接）：
void SomeFunction() {
    MYSQL* sql = nullptr;
    SqlConnRAII raii(&sql, SqlConnPool::Instance());  // 获取连接
    // 使用 sql 进行数据库操作...
}  // 函数结束时 raii 析构 → 自动归还连接 ✓
```

---

### 第11步：实现 WebServer 主逻辑（最核心！）

**目标**：整合以上所有模块，实现完整的服务器主循环

**文件**：`code/server/webserver.h` 和 `code/server/webserver.cpp`

**构造函数初始化流程**：
```
WebServer::WebServer(port, trigMode, timeoutMS, ...)
    │
    ├── 1. 设置资源目录 srcDir_ = cwd + "/resources/"
    │
    ├── 2. 初始化 HttpConn 全局变量（srcDir、userCount=0）
    │
    ├── 3. 初始化 SqlConnPool（连接MySQL）
    │
    ├── 4. 设置 Epoll 触发模式（ET/LT组合）
    │     listenEvent_: EPOLLRDHUP | (EPOLLET?)
    │     connEvent_:   EPOLLRDHUP | EPOLLET | EPOLLONESHOT
    │
    ├── 5. 创建 Socket（socket → setsockopt → bind → listen → epoll_add）
    │     ├── setsockopt(SO_LINGER)     优雅关闭
    │     ├── setsockopt(SO_REUSEADDR)  端口复用
    │     └── SetFdNonblock             非阻塞
    │
    └── 6. 初始化日志系统
```

**Start() 主事件循环（整个项目的灵魂！）**：
```
void WebServer::Start() {
    while(!isClose_) {
        // 1. 获取最近定时器的超时时间（如果没有定时器则 -1 永久阻塞）
        int timeMS = (timeoutMS_ > 0) ? timer_->GetNextTick() : -1;
        
        // 2. 等待事件（核心！阻塞在这里）
        int eventCnt = epoller_->Wait(timeMS);
        
        // 3. 处理所有就绪事件
        for(i = 0; i < eventCnt; i++) {
            int fd = epoller_->GetEventFd(i);
            uint32_t events = epoller_->GetEvents(i);
            
            if(fd == listenFd_) {
                DealListen_();              // ★ 新连接到来
            }
            else if(events & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) {
                CloseConn_(&users_[fd]);     // ★ 错误/断开
            }
            else if(events & EPOLLIN) {
                DealRead_(&users_[fd]);      // ★ 可读
            }
            else if(events & EPOLLOUT) {
                DealWrite_(&users_[fd]);     // ★ 可写
            }
        }
    }
}
```

**各事件处理函数的关系图**：
```
DealListen_()
    │ accept() 获取新连接 fd
    │ users_[fd].init(fd, addr)     初始化 HttpConn
    │ timer_->add(fd, timeout, cb)  添加定时器
    │ epoller_->AddFd(fd, EPOLLIN)  关注可读事件
    └── SetFdNonblock(fd)           设为非阻塞

DealRead_(client)
    │ timer_->adjust(fd, timeout)   刷新定时器（连接活跃了）
    └── threadpool_->AddTask(OnRead_)
            │
            ▼
        OnRead_(client)
            │ client->read()  → 数据读入 readBuffer
            └── OnProcess(client)
                    │
                    ▼
                OnProcess(client)
                    │ client->process()
                    │     ├── request_.parse(readBuffer)   解析请求
                    │     └── response_.MakeResponse()     生成响应
                    │
                    └── epoll ModFd:
                        ├── 成功且有待写数据 → EPOLLOUT
                        └── 需要继续读       → EPOLLIN

DealWrite_(client)
    │ timer_->adjust(fd, timeout)   刷新定时器
    └── threadpool_->AddTask(OnWrite_)
            │
            ▼
        OnWrite_(client)
            │ client->write()  → writev 发送响应
            │
            ├── 发送完毕 + KeepAlive → 回到 OnProcess 继续处理
            ├── 发送完毕 + 非KeepAlive → CloseConn_()
            └── EAGAIN (没发完)       → 继续监听 EPOLLOUT

CloseConn_(client)
    │ epoller_->DelFd(fd)  从 epoll 中移除
    │ client->Close()      关闭 fd，清理资源
    └── userCount--        连接计数减1
```

---

### 第12步：main.cpp 入口 + 静态资源 + 构建

**main.cpp**：
```cpp
#include <unistd.h>
#include "server/webserver.h"

int main() {
    // 参数依次为：
    // port, trigMode, timeoutMS, OptLinger,
    // sqlPort, sqlUser, sqlPwd, dbName,
    // connPoolNum, threadNum, openLog, logLevel, logQueueSize
    WebServer server(
        1316, 3, 60000, false,             // 端口, ET模式, 60秒超时, 不优雅退出
        3306, "root", "root", "webserver", // MySQL配置
        12, 6, true, 1, 1024               // 连接池12, 线程池6, 开启日志
    );
    server.Start();
}
```

**Makefile**：
```makefile
CXX = g++
CXXFLAGS = -std=c++14 -O2 -Wall -pthread

# MySQL 配置（根据实际安装路径调整）
MYSQL_INC = /usr/include/mysql
MYSQL_LIB = /usr/lib/x86_64-linux-gnu

SRCDIR = code
OBJDIR = build
TARGET = bin/server

SRCS = $(shell find $(SRCDIR) -name '*.cpp')
OBJS = $(patsubst $(SRCDIR)/%.cpp,$(OBJDIR)/%.o,$(SRCS))

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ -L$(MYSQL_LIB) -lmysqlclient -lpthread

$(OBJDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -I$(MYSQL_INC) -c $< -o $@

.PHONY: clean test
clean:
	rm -rf $(OBJDIR) $(TARGET)

test:
	cd test && make
```

**静态资源文件** (`resources/`)：
- `index.html` — 首页（含注册/登录链接）
- `login.html` — 登录表单（POST 到 `/login`）
- `register.html` — 注册表单（POST 到 `/register`）
- `welcome.html` — 登录/注册成功后的欢迎页
- `error.html` — 错误页面
- `image/`, `js/`, `css/` — 各类资源文件

---

## 阶段五：集成测试与优化

### 5.1 单元测试

```bash
# 编译测试
cd test
make
./test

# 应该测试以下模块：
# ✅ Buffer: Append/Retrieve/ReadFd/WriteFd
# ✅ BlockQueue: push/pop 多线程正确性
# ✅ Log: 同步/异步写入
# ✅ ThreadPool: 任务执行顺序和完整性
```

### 5.2 功能测试

```bash
# 1. 启动服务器
./bin/server

# 2. 浏览器访问
curl http://localhost:1316/
curl http://localhost:1316/login.html
curl http://localhost:1316/register.html

# 3. 测试注册/登录
curl -X POST -d "username=test&password=123456" http://localhost:1316/register
curl -X POST -d "username=test&password=123456" http://localhost:1316/login

# 4. 测试图片等静态资源
curl -I http://localhost:1316/image/logo.jpg
```

### 5.3 压力测试

```bash
# 安装 webbench
apt-get install webbench ctags

# 不同并发级别的压力测试
./webbench-1.5/webbench -c 100  -t 10 http://localhost:1316/
./webbench-1.5/webbench -c 1000 -t 10 http://localhost:1316/
./webbench-1.5/webbench -c 5000 -t 10 http://localhost:1316/

# 目标指标：
# - QPS >= 10,000
# - 0 个 failed requests
# - 响应时间稳定
```

### 5.4 内存泄漏检测

```bash
# 使用 valgrind 检测内存泄漏
valgrind --leak-check=full ./bin/server

# 确保输出中包含：
# All heap blocks were freed -- no leaks are possible
```

### 5.5 常见问题排查

| 问题 | 可能原因 | 解决方案 |
|------|---------|---------|
| 端口被占用 | 上次进程未退出 | `killall server` 或改端口 |
| MySQL 连接失败 | 密码错误/服务未启动 | 检查 MySQL 服务状态和密码 |
| 静态资源404 | resources 目录路径不对 | 确保 resources/ 在程序工作目录下 |
| ET模式下数据不完整 | 没有循环读完数据 | read/write 必须用 while 循环 + EAGAIN 判断 |
| 线程池任务丢失 | 任务抛异常导致线程退出 | try-catch 保护任务执行 |
| 定时器不生效 | timeoutMS 设为了0 | 确保超时时间 > 0 |

---

## 附录：Linux 系统调用速查表

### 网络 Socket 相关

| 函数 | 头文件 | 作用 | 本项目中用途 |
|------|--------|------|------------|
| `socket()` | `<sys/socket.h>` | 创建套接字 | 创建 listenFd |
| `bind()` | `<sys/socket.h>` | 绑定地址 | 绑定端口 |
| `listen()` | `<sys/socket.h>` | 开始监听 | 开始接受连接 |
| `accept()` | `<sys/socket.h>` | 接受连接 | 接收新客户端 |
| `connect()` | `<sys/socket.h>` | 发起连接 | （本服务端不用） |
| `send()` | `<sys/socket.h>` | 发送数据 | 发送错误信息 |
| `recv/read()` | `<sys/socket.h>` | 读取数据 | 读取请求数据 |
| `writev()` | `<sys/uio.h>` | 分散写 | 高效发送响应 |
| `readv()` | `<sys/uio.h>` | 分散读 | 高效读取数据 |

### 文件 I/O 相关

| 函数 | 头文件 | 作用 | 本项目中用途 |
|------|--------|------|------------|
| `open()` | `<fcntl.h>` | 打开文件 | 打开静态资源文件 |
| `close()` | `<unistd.h>` | 关闭文件/Socket | 关闭连接和文件 |
| `fcntl()` | `<fcntl.h>` | 文件控制 | 设置非阻塞 O_NONBLOCK |
| `stat()` | `<sys/stat.h>` | 获取文件信息 | 检查资源是否存在、获取大小 |
| `mmap()` | `<sys/mman.h>` | 内存映射 | 高效传输静态文件 |
| `munmap()` | `<sys/mman.h>` | 解除映射 | 传输完成后清理 |
| `write()` | `<unistd.h>` | 写入 | 写入响应数据 |

### Epoll 相关

| 函数/宏 | 作用 |
|---------|------|
| `epoll_create1()` | 创建 epoll 实例 |
| `epoll_ctl(ADD/MOD/DEL)` | 注册/修改/删除事件 |
| `epoll_wait()` | 等待事件 |
| `EPOLLIN` | 可读事件 |
| `EPOLLOUT` | 可写事件 |
| `EPOLLET` | 边缘触发模式 |
| `EPOLLONESHOT` | 一次触发 |
| `EPOLLRDHUP` | 对方关闭连接 |

### 多线程相关

| 函数/类 | 头文件 | 作用 |
|---------|--------|------|
| `std::thread` | `<thread>` | 线程 |
| `std::mutex` | `<mutex>` | 互斥锁 |
| `lock_guard` | `<mutex>` | RAII 锁管理 |
| `condition_variable` | `<condition_variable>` | 条件变量 |
| `sem_t/sem_wait/sem_post` | `<semaphore.h>` | 信号量 |
| `std::atomic<T>` | `<atomic>` | 原子变量 |

### Socket 选项

| 选项 | 作用 | 本项目用法 |
|------|------|-----------|
| `SO_REUSEADDR` | 端口复用 | 重启时可立即绑定同端口 |
| `SO_LINGER` | 优雅关闭 | 控制 close 时是否等待数据发完 |

---

## 📚 推荐学习资源

### 书籍
1. **《Linux高性能服务器编程》— 游双**（本项目的主要参考书，必读！）
2. **《UNIX网络编程 卷1：套接字联网API》— Stevens**（网络编程圣经）
3. **《POSIX多线程程序设计》— Butenhof**（多线程深入理解）
4. **《Effective C++》— Scott Meyers**（C++最佳实践）

### 在线资源
- [Epoll 原理详解](https://github.com/anonymer/TinyWebServer/tree/master/docs)（配套项目文档）
- [Linux man pages](https://man7.org/linux/man-pages/)（系统调用官方手册）
- [HTTP/1.1 RFC 2616](https://tools.ietf.org/html/rfc2616)（HTTP 协议规范）

---

## 🎯 学习建议

1. **不要一开始就写完整项目！** 按照上面的 12 步顺序，每一步都独立编译运行测试
2. **先跑通最小版本**：只实现 Socket + accept + read + write + "Hello World"，然后再逐步添加功能
3. **善用日志！** 每一步都加 LOG_INFO 输出，方便追踪问题
4. **边写边画图**：画出数据流图，理解每个字节是怎么流动的
5. **阅读参考代码**：本仓库就是最好的参考答案，但一定要先自己尝试再看
6. **做实验**：对比 LT vs ET 性能差异、有无连接池的性能差异等

> **记住：最好的学习方式是自己亲手敲一遍每一行代码，而不是复制粘贴。**

---

*祝你编码愉快！🚀*
