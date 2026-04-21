# 📚 WebServer 项目知识点大全

> 本文档系统整理了 WebServer 项目涉及的全部技术知识点，按类别分节，适合面试复习和深度学习

---

## 目录

- [一、Linux 系统编程](#一linux-系统编程)
  - 1.1 文件描述符（File Descriptor）
  - 1.2 五种 I/O 模型
  - 1.3 Epoll I/O 多路复用
  - 1.4 Socket API 全流程
  - 1.5 非阻塞 I/O 与 fcntl
  - 1.6 mmap 内存映射
- [二、网络编程](#二网络编程)
  - 2.1 TCP/IP 基础
  - 2.2 HTTP 协议详解
  - 2.3 Socket 选项
- [三、C++ 编程技术](#三c-编程技术)
  - 3.1 C++11/14 新特性
  - 3.2 STL 容器与算法
  - 3.3 智能指针与内存管理
  - 3.4 正则表达式
- [四、多线程编程](#四多线程编程)
  - 4.1 线程基础
  - 4.2 互斥锁与同步
  - 4.3 条件变量
  - 4.4 信号量
  - 4.5 原子操作
- [五、设计模式](#五设计模式)
  - 5.1 单例模式
  - 5.2 RAII（资源获取即初始化）
  - 5.3 Reactor 模式
  - 5.4 生产者-消费者模型
- [六、数据结构与算法](#六数据结构与算法)
  - 6.1 小根堆（定时器）
  - 6.2 双指针缓冲区
  - 6.3 哈希表（MIME 映射）
  - 6.4 有限状态机（HTTP 解析）
- [七、数据库](#七数据库)
  - 7.1 MySQL C API
  - 7.2 连接池设计
- [八、项目架构与性能优化](#八项目架构与性能优化)
  - 8.1 Reactor 多线程模型
  - 8.2 ET vs LT 触发模式
  - 8.3 EPOLLONESHOT 机制
  - 8.4 定时器管理
  - 8.5 异步日志系统
- [九、构建工具与调试](#九构建工具与调试)

---

## 一、Linux 系统编程

### 1.1 文件描述符（File Descriptor）

#### 核心概念

```c
int fd = socket(AF_INET, SOCK_STREAM, 0);  // fd 是非负整数
```

| 要点 | 说明 |
|------|------|
| **本质** | 内核为每个进程维护的"打开文件记录表"的索引 |
| **范围** | 每个进程默认最多打开 1024 个（`ulimit -n` 查看/修改） |
| **预留** | 0=stdin, 1=stdout, 2=stderr |
| **本项目使用** | listenFd_（监听套接字）、客户端 fd（每个连接一个） |

#### 关键操作

```c
#include <unistd.h>
#include <fcntl.h>

// 获取/设置 fd 标志
int flags = fcntl(fd, F_GETFL, 0);        // 获取文件状态标志
fcntl(fd, F_SETFL, flags | O_NONBLOCK);   // 设置非阻塞

// 关闭 fd
close(fd);                                 // 释放文件描述符
```

#### MAX_FD 的意义

```cpp
static const int MAX_FD = 65536;  // 项目中定义的最大 fd 数
// Linux 下理论最大值 = 65535（16位 short 上限）
// 通过 users_ (unordered_map<int, HttpConn>) 管理
```

---

### 1.2 五种 I/O 模型

#### 对比总览

```
┌────────────┬──────────────────┬──────────────┬─────────────────────────┐
│   模式      │   阻塞行为        │    效率       │     适用场景            │
├────────────┼──────────────────┼──────────────┼─────────────────────────┤
│ 阻塞 I/O    │ 等待数据+等待拷贝 │ ★☆☆☆☆       │ 简单场景，连接数少        │
│ 非阻塞 I/O  │ 轮询(忙等待)      │ ★★☆☆☆       │ 少量连接，需要非阻塞语义   │
│ I/O 复用    │ 阻塞在 select等   │ ★★★★☆       │ ★ 本项目核心！高并发首选   │
│ 信号驱动 I/O │ 信号通知         │ ★★★☆☆       │ 特殊场景                │
│ 异步 I/O    │ 内核完成后通知     │ ★★★★★       │ Linux AIO，较少使用       │
└────────────┴──────────────────┴──────────────┴─────────────────────────┘
```

#### 各模型详细说明

**① 阻塞 I/O（Blocking I/O）**
```
应用程序          内核
  │                 │
  │── read() ──────→│  等待数据到达（阻塞）
  │                 │  （数据到达后）
  │←── 数据 ────────│  拷贝数据到用户空间（阻塞）
  │                 │
  │  处理数据        │
```
- 最简单的模型，但一个线程一次只能处理一个连接

**② 非阻塞 I/O（Non-blocking I/O）**
```
应用程序          内核
  │                 │
  │── read() ──────→│  无数据 → 立即返回 EAGAIN
  │←── EAGAIN ─────│
  │── read() ──────→│  无数据 → 立即返回 EAGAIN
  │←── EAGAIN ┘────│   ...（忙循环/轮询）
  │── read() ──────→│  有数据！返回数据
  │←── 数据 ───────│
```
- 需要 `fcntl(fd, F_SETFL, O_NONBLOCK)` 设置
- 缺点：CPU 空转浪费（轮询开销大）

**③ I/O 多路复用（I/O Multiplexing）— ★本项目使用**
```
应用程序          内核（epoll/select）
  │                    │
  │── epoll_wait() ───→│  监控多个 fd（阻塞等待）
  │←── "fd 3 可读" ──│
  │── read(fd3) ────→│  读取 fd3 数据
  │←── 数据 ─────────│
  │── epoll_wait() ──→│  继续监控...
```
- 优势：单线程可同时监控数千个连接
- 核心 API：`select()` / `poll()` / `epoll()`（Linux 最佳）

**④ 信号驱动 I/O（Signal-driven I/O）**
```
应用程序          内核
  │                 │
  │── sigaction() → │  注册 SIGIO 信号处理函数
  │                 │
  │  (做其他事情)    │  数据到达时发送 SIGIO 信号
  │←── SIGIO ───────│
  │── 在信号处理函数  │
  │   中读取数据     │
```
- 适用于特殊场景，编程复杂度高

**⑤ 异步 I/O（Asynchronous I/O — AIO）**
```
应用程序          内核
  │                 │
  │── aio_read() ───→│  立即返回，内核负责：
  │  (继续执行)      │  ①等待数据 ②拷贝数据 ③通知完成
  │                 │
  │←── 回调/信号 ───│  数据已在用户缓冲区中
```
- 真正的异步：内核完成全部工作后通知应用
- Linux AIO 支持不完善，实际使用较少

#### 为什么选择 epoll？

| 特性 | select | poll | **epoll** |
|------|--------|------|----------|
| 时间复杂度 | O(n) | O(n) | **O(1)** |
| 最大连接数 | FD_SETSIZE (1024) | 无限制 | 无限制 |
| 数据拷贝 | 每次都拷贝 fd_set | 每次都拷贝 fds数组 | **只拷贝一次**（内核维护）|
| 触发模式 | LT | LT | **LT + ET** |
| 效率 | 连接越多越低效 | 同左 | **连接越多优势越大** |

---

### 1.3 Epoll I/O 多路复用 — 🔑项目灵魂

#### 三大核心函数

##### ① epoll_create / epoll_create1 — 创建 epoll 实例

```c
#include <sys/epoll.h>

// 传统方式（size 参数在现代内核中被忽略，但必须 > 0）
int epoll_create(int size);

// 推荐方式（EPOLL_CLOEXEC：fork 时自动关闭）
int epoll_create1(int flags);

// 返回值：成功返回 epoll fd，失败返回 -1
// 本项目用法：
Epoller::Epoller(int maxEvent) 
    : epollFd_(epoll_create(512)), events_(maxEvent) {}
```

##### ② epoll_ctl — 注册/修改/删除事件

```c
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event);
```

| 参数 | 说明 |
|------|------|
| `epfd` | epoll 实例的 fd |
| `op` | 操作类型（见下表） |
| `fd` | 目标文件描述符 |
| `event` | 事件结构体（见下文）|

**操作类型（op）**：

| 操作 | 宏 | 说明 |
|------|-----|------|
| 添加 | `EPOLL_CTL_ADD` | 将 fd 加入 epoll 监控 |
| 修改 | `EPOLL_CTL_MOD` | 修改已注册 fd 的事件 |
| 删除 | `EPOLL_CTL_DEL` | 从 epoll 中移除 fd |

**事件结构体（epoll_event）**：

```c
struct epoll_event {
    uint32_t events;   // 事件类型（位掩码）
    epoll_data_t data; // 用户数据（通常存 fd）
};

typedef union epoll_data {
    void* ptr;
    int fd;            // ★ 最常用：存储 fd
    uint32_t u32;
    uint64_t u64;
} epoll_data_t;
```

**关键事件类型（events 位掩码）**：

| 事件宏 | 值 | 说明 | 本项目用途 |
|--------|-----|------|-----------|
| `EPOLLIN` | 0x001 | 可读事件（含对端关闭）| 监听客户端请求 |
| `EPOLLOUT` | 0x002 | 可写事件 | 发送响应数据 |
| `EPOLLRDHUP` | 0x2000 | 对端关闭或半关闭 | 检测断连 |
| `EPOLLERR` | 0x008 | 错误发生 | 错误检测 |
| `EPOLLHUP` | 0x010 | 挂断（对方关闭）| 错误检测 |
| `EPOLLET` | 80000000 | **边缘触发（Edge Triggered）** | ★ 核心触发模式 |
| `EPOLLONESHOT` | 40000000 | **只触发一次** | ★ 避免多线程竞争 |

##### ③ epoll_wait — 等待事件就绪

```c
int epoll_wait(int epfd, struct epoll_event *events,
               int maxevents, int timeout);
```

| 参数 | 说明 |
|------|------|
| `epfd` | epoll 实例 fd |
| `events` | **输出参数**：存放就绪事件的数组 |
| `maxevents` | events 数组大小（> 0）|
| `timeout` | 超时时间（毫秒）：-1=永久阻塞，0=立即返回，>0=超时毫秒数 |
| **返回值** | 就绪的事件数量（≥ 0），出错返回 -1 |

#### ET vs LT 触发模式（⭐重点理解）

##### LT（Level Triggered，水平触发）— 默认模式

```
特点：
├── 只要读缓冲区有数据可读，就会一直通知
├── 只要写缓冲区有空间可写，就会一直通知
├── 编程简单，不容易丢失事件
└── 可能重复触发同一事件（效率较低）

数据流动示意：
  [内核缓冲区]          [epoll]           [应用]
  ████████░░  ← 数据   │ 通知! 可读! │    │
  ████████░░            │ 通知! 可读! │    │ 还没读完
  ████████░░            │ 通知! 可读! │    │
  ░░░░░░░░░░  ← 应用   │              │    │ 读完了
             读完                   │              │
```

##### ET（Edge Triggered，边缘触发）— ★本项目使用

```
特点：
├── 只有状态变化时才通知（无→有，或 有→无）
├── 必须一次性读完/写完所有数据
├── 配合非阻塞 I/O + 循环读写
└── 效率高，减少系统调用次数

数据流动示意：
  [内核缓冲区]          [epoll]           [应用]
  ░░░░░░░░░░            │              │
  ████████░░  ← 数据到来 │ 通知! 变化! │    │ 只通知一次！
  ████████░░            │              │    │ 必须循环读完
  ████████░░            │              │ ←── read() 循环
  ████████░░            │              │ ←── read()
  ░░░░░░░░░░  ← 读完    │              │ ←── read() 返回 EAGAIN
                        │              │
  新数据到达             │ 通知! 变化! │    │ 再次通知
```

**ET 模式的正确读写代码模板（本项目核心！）**：

```cpp
// ====== ET 模式下的正确读取方式 ======
ssize_t HttpConn::read(int* saveErrno) {
    ssize_t len = -1;
    do {                                    // ★ 必须 while 循环
        len = readBuff_.ReadFd(fd_, saveErrno);
        if (len <= 0) {
            break;                          // 读完了或出错了
        }
    } while (isET);                         // ET 模式下继续尝试读
    return len;
}
```

---

### 1.4 Socket API 全流程

#### 服务端完整创建流程

```c
// ========== Step 1: 创建 socket ==========
int sockfd = socket(AF_INET, SOCK_STREAM, 0);

// ========== Step 2: 设置 Socket 选项 ==========
// SO_REUSEADDR — 端口复用（避免 TIME_WAIT 占用端口）
setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));
// SO_LINGER — 优雅关闭
struct linger optLinger = { .l_onoff = 1, .l_linger = 1 };
setsockopt(sockfd, SOL_SOCKET, SO_LINGER, &optLinger, sizeof(optLinger));

// ========== Step 3: 绑定地址 ==========
struct sockaddr_in addr = { .sin_family = AF_INET, 
                            .sin_addr.s_addr = htonl(INADDR_ANY),
                            .sin_port = htons(port) };
bind(sockfd, (struct sockaddr*)&addr, sizeof(addr));

// ========== Step 4: 开始监听 ==========
listen(sockfd, SOMAXCONN);

// ========== Step 5: 接受连接（ET 模式下需循环 accept）==========
do {
    int clientfd = accept(sockfd, &client_addr, &len);
    fcntl(clientfd, F_SETFL, fcntl(clientfd, F_GETFL, 0) | O_NONBLOCK);
    epoll_ctl(epoll_fd, EPOLL_CTL_ADD, clientfd, &ev);
} while(listenEvent & EPOLLET);

// ========== Step 6-7: 读写 + 关闭 ==========
read(clientfd, buffer, size);
write(clientfd, response, size);
close(clientfd);
```

### 1.5 非阻塞 I/O 与 fcntl

```c
// 获取当前文件状态标志
int flags = fcntl(fd, F_GETFL, 0);
// 添加非阻塞标志
fcntl(fd, F_SETFL, flags | O_NONBLOCK);

// EAGAIN/EWOULDBLOCK 错误处理
ssize_t n = read(fd, buf, sizeof(buf));
if(n < 0 && errno == EAGAIN) { break; }  // 不是真错误，只是暂无数据
```

### 1.6 mmap 内存映射

#### 核心优势：减少数据拷贝

```
传统方式（read + write）— 两次拷贝：
  磁盘 → [内核] → [用户空间] → [内核] → 网卡

mmap 方式 — 减少一次拷贝：
  磁盘 → [内核] ──mmap映射──→ [用户空间直接访问]
```

#### 使用方式

```c
struct stat filestat;
stat(filepath, &filestat);
int fd = open(filepath, O_RDONLY);
char* mmFile = (char*)mmap(0, filestat.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
close(fd);  // mmap 成功后可立即 close
write(client_fd, mmFile, filestat.st_size);  // 直接发送
munmap(mmFile, filestat.st_size);  // 用完解除映射
```

## 二、网络编程

### 2.1 TCP/IP 基础

| 要点 | 说明 |
|------|------|
| **三次握手** | SYN → SYN+ACK → ESTABLISHED |
| **四次挥手** | FIN → ACK → FIN → ACK → TIME_WAIT(2MSL) |
| **TIME_WAIT** | 通过 `SO_REUSEADDR` 解决端口复用问题 |
| **字节序** | `htonl/htons` 主机序→网络序；`ntohl/ntohs` 反向转换 |

### 2.2 HTTP 协议详解

#### 请求报文格式
```
GET /index.html HTTP/1.1\r\n         ← 请求行（方法+URI+版本）
Host: localhost:1316\r\n              ← 请求头（键值对）
Connection: keep-alive\r\n
\r\n                                  ← 空行（头部结束）
                                      ← GET 无 Body
```

#### POST 请求示例
```
POST /login HTTP/1.1\r\n
Content-Type: application/x-www-form-urlencoded\r\n
Content-Length: 27\r\n
\r\n
username=admin&password=123456       ← Body（表单数据）
```

#### 响应报文格式
```
HTTP/1.1 200 OK\r\n                  ← 状态行（版本+状态码+描述）
Connection: keep-alive\r\n          ← 响应头
Content-Length: 2048\r\n
Content-Type: text/html\r\n
\r\n                                  ← 空行
<!DOCTYPE html>...</html>           ← 响应体
```

#### MIME 类型映射表（本项目实现 18 种）

| 后缀 | Content-Type | 渲染方式 |
|------|-------------|---------|
| `.html` | text/html | HTML 页面 |
| `.css` | text/css | 样式表 |
| `.js` | text/javascript | JavaScript |
| `.jpg/.jpeg` | image/jpeg | JPEG 图片 |
| `.png` | image/png | PNG 图片 |
| `.gif` | image/gif | GIF 动图 |
| `.ico` | image/x-icon | 图标 |
| `.xml` | text/xml | XML 文档 |
| `.pdf` | application/pdf | PDF 文档 |

#### Keep-Alive 长连接机制

```
短连接：每次请求都经历 TCP 三次握手 + 四次挥手（开销大）
长连接：一个 TCP 连接处理多次 HTTP 请求（本项目支持）

实现要点：
1. 解析请求头检查 Connection: keep-alive
2. 响应头中加入 Connection: keep-alive
3. 写完成后若 KeepAlive 则继续监听 EPOLLIN，否则 CloseConn
```

### 2.3 Socket 选项

| 选项 | 类型 | 说明 |
|------|------|------|
| `SO_REUSEADDR` | int | 端口复用（重启时可绑定 TIME_WAIT 端口）|
| `SO_LINGER` | linger | 优雅关闭控制 |
| `SO_RCVBUF` | int | 接收缓冲区大小 |
| `SO_SNDBUF` | int | 发送缓冲区大小 |
| `TCP_NODELAY` | int | 禁用 Nagle 算法 |

---

## 三、C++ 编程技术

### 3.1 C++11/14 新特性

#### 智能指针
```cpp
std::unique_ptr<HeapTimer> timer_(new HeapTimer());      // 独占所有权
std::shared_ptr<Pool> pool_ = std::make_shared<Pool>();  // 共享所有权
```

#### Lambda 表达式（项目核心用法）
```cpp
// 作为线程池任务
threadpool_->AddTask(std::bind(&WebServer::OnRead_, this, client));

// 作为定时器回调
timer_->add(fd, timeoutMS_, std::bind(&WebServer::CloseConn_, this, &users_[fd]));

// 作为线程函数（值捕获 shared_ptr）
std::thread([pool = pool_] {
    unique_lock<mutex> locker(pool->mtx);
    while(true) {
        if(!pool->tasks.empty()) {
            auto task = move(pool->tasks.front());
            pool->tasks.pop();
            locker.unlock(); task(); locker.lock();
        } else if(pool->isClosed) break;
        else pool->cond.wait(locker);
    }
}).detach();
```

#### 其他新特性
- `auto` / 范围 for / `nullptr`
- 右值引用与移动语义（`std::forward` 完美转发）
- `override` / `final` / `= default`

### 3.2 STL 容器与算法

| 容器 | 本项目用途 | 操作复杂度 |
|------|-----------|-----------|
| `unordered_map<K,V>` | HTTP头/MIME/状态码/用户连接管理 | O(1) 平均查找 |
| `unordered_set<V>` | 默认 HTML 页面集合 | O(1) 平均查找 |
| `vector<char>` | Buffer 底层存储 / 小根堆 | 尾部 O(1)，中间 O(n) |
| `vector<epoll_event>` | Epoller 就绪事件数组 | O(1) 索引 |
| `queue<function<void()>>` | 线程池任务队列 | push/pop O(1) |
| `deque<T>` | BlockDeque 日志队列 | 两端 O(1) |
| `string` | HTTP 方法/路径/版本/Body | 各操作不同 |

### 3.3 RAII（资源获取即初始化）

> **核心理念**：资源在构造函数中获取，在析构函数中释放。利用 C++ 的对象生命周期自动管理资源。

#### SqlConnRAII（经典示例）
```cpp
class SqlConnRAII {
public:
    SqlConnRAII(MYSQL** sql, SqlConnPool* pool) {
        *sql = pool->GetConn();   // 构造时获取连接
        sql_ = *sql; connpool_ = pool;
    }
    ~SqlConnRAII() {
        if(sql_) connpool_->FreeConn(sql_);  // 析构时自动归还！
    }
};
// 使用：不用担心忘记 FreeConn，即使中途 return 或异常也能正确释放
MYSQL* sql = nullptr;
SqlConnRAII raii(&sql, SqlConnPool::Instance());
// ... 使用 sql ...
// 函数结束时 raii 析构 → 自动 FreeConn ✓
```

#### 项目中的 RAII 应用汇总

| 场景 | RAII 实现 | 资源 | 获取 | 释放 |
|------|----------|------|------|------|
| DB 连接 | `SqlConnRAII` | MySQL 连接 | 构造函数 GetConn | 析构函数 FreeConn |
| 日志文件 | `Log::~Log()` | FILE* fp | init() fopen | 析构函数 fclose |
| mmap 映射 | `HttpResponse::~HttpResponse()` | mmap 区域 | AddContent_ mmap | UnmapFile_ munmap |
| epoll fd | `Epoller::~Epoller()` | epoll fd | 构造 epoll_create | 析构函数 close |
| 互斥锁 | `std::lock_guard` | mutex | 构造加锁 | 析构解锁 |

### 3.4 正则表达式（HTTP 解析核心）

```cpp
#include <regex>

// ① 请求行正则："GET /index.html HTTP/1.1"
regex patten("^([^ ]*) ([^ ]*) HTTP/([^ ]*)$");
//   ^([^ ]*)  → 方法（GET/POST）
//   ([^ ])   → 空格分隔
//   ([^ ]*)  → 路径（/index.html）
//   HTTP/
//   ([^ ]*)  → 版本（1.1）

// ② 请求头正则："Host: localhost:1316"
regex header_patten("^([^:]*): ?(.*)$");
//   ([^:]*)  → 头部名称（Host）
//   : ?      → 冒号 + 可选空格
//   (.*)     → 头部值（localhost:1316）

smatch subMatch;
if(regex_match(line, subMatch, patten)) {
    method_ = subMatch[1];  // "GET"
    path_ = subMatch[2];    // "/index.html"
    version_ = subMatch[3]; // "1.1"
}
```

---

## 四、多线程编程

### 4.1 线程基础

```
本项目线程架构：
  主线程（Reactor）：epoll_wait 事件循环 + 事件分发
  工作线程（ThreadPool）：固定 N 个（默认 6），从任务队列取任务执行
  异步日志线程（Log）：独立线程，从阻塞队列取日志写入文件
```

### 4.2 互斥锁与同步

#### lock_guard vs unique_lock

```cpp
// lock_guard（简单场景，RAII 加解锁）
{ std::lock_guard<std::mutex> locker(mtx_); /*临界区*/ }

// unique_lock（需要手动 unlock 时，如条件变量配合）
std::unique_lock<std::mutex> locker(mtx_);
locker.unlock();  // 执行耗时操作前先释放锁
task();          // 执行任务
locker.lock();   // 任务完成后重新加锁
```

#### Buffer 为什么不需要锁？
```
因为每个 HttpConn 有独立的 readBuff_/writeBuff_
且 EPOLLONESHOT 保证同一时刻只有一个线程处理同一个 fd
所以不存在多线程并发访问同一个 Buffer 的情况
这大大减少了锁竞争！
```

### 4.3 条件变量

```cpp
std::condition_variable cond;

// 生产者
{ lock_guard<mutex> l(mtx_); tasks.push(task); }
cond.notify_one();  // 唤醒一个消费者

// 消费者（工作线程主循环）
unique_lock<mutex> locker(mtx_);
while(true) {
    if(!tasks.empty()) { auto t=move(tasks.front()); tasks.pop(); locker.unlock(); t(); locker.lock(); }
    else if(isClosed) break;
    else cond.wait(locker);  // 阻塞等待被唤醒
}
```

### 4.4 信号量（POSIX sem_t）

```cpp
#include <semaphore.h>
sem_t semId_;

sem_init(&semId_, 0, MAX_CONN_);  // 初始化为连接数

// P 操作（GetConn — 获取连接）
sem_wait(&semId_);  // 计数器 -1，若为 0 则阻塞

// V 操作（FreeConn — 归还连接）
sem_post(&semId_);  // 计数器 +1，唤醒等待者
```

> **为什么不用简单的 if(empty) 判断？** → 存在 TOCTOU 竞态条件！信号量的 P/V 操作是原子性的。

### 4.5 原子操作

```cpp
#include <atomic>
std::atomic<int> userCount;  // 连接计数（原子变量）
std::atomic<size_t> readPos_;  // Buffer 读位置
std::atomic<size_t> writePos_; // Buffer 写位置
```

| 维度 | atomic | mutex |
|------|--------|-------|
| 性能 | ★★★★★ 快（无上下文切换）| 较慢（可能引起切换）|
| 适用 | 计数器/标志位 | 多语句临界区 |

---

## 五、设计模式

### 5.1 单例模式（Singleton）

```cpp
class SqlConnPool {
public:
    static SqlConnPool* Instance() {
        static SqlConnPool pool;  // C++11 局部静态变量，线程安全
        return &pool;
    }
private:
    SqlConnPool();  // 私有构造
};
// 同样用于 Log 类
```

> **为什么线程安全？** C++11 标准规定：如果多个线程并发初始化同一局部 static 变量，只有一个线程执行初始化，其他阻塞等待。

### 5.2 Reactor 模式（⭐项目核心架构）

```
传统（每连接每线程）: 10000连接 = 10000线程 → 资源耗尽

Reactor（本项目）: 1个主线程(Reactor) + N个工作线程 = 处理10000+连接

主循环：
  while(running) {
    events = epoll_wait(timeout);     // 1. 等待事件
    for each event:                   // 2. 分发事件
      if(listen_fd) DealListen();
      else if(read) DealRead();
      else if(write) DealWrite();
  }

DealRead 流程：
  DealRead_(client) 
    → threadpool->AddTask(OnRead_)
      → OnRead_: client->read() → OnProcess_: parse + MakeResponse → ModFd(EPOLLOUT)
      
DealWrite 流程：
  DealWrite_(client)
    → threadpool->AddTask(OnWrite_)
      → OnWrite_: client->write() → if(KeepAlive) OnProcess_ else CloseConn_
```

### 5.3 生产者-消费者模型

项目中两处应用：
1. **线程池**：主线程生产任务 → 工作线程消费任务（queue\<function\>\>）
2. **日志系统**：业务线程生产日志 → 异步写线程消费日志（BlockDeque\<string\>）

### 5.4 观察者模式（定时器回调）

```cpp
// 定时器过期时触发回调（观察者模式的思想）
timer_->add(fd, timeoutMS_, std::bind(&WebServer::CloseConn_, this, &users_[fd]));
// 当定时器超时时自动调用 CloseConn_ 关闭连接
```

---

## 六、数据结构与算法

### 6.1 小根堆（Heap Timer）— 定时器数据结构

#### 为什么选小根堆？

| 结构 | 插入 | 删除调整 | 获取最小值 |
|------|------|---------|-----------|
| 有序链表 | O(n) | O(1) | O(1) |
| **小根堆** | **O(log n)** | **O(log n)** | **O(1)** ★ |
| 时间轮 | O(1) | O(1) | O(1) |

选择原因：获取最近过期节点 O(1)，调整已有节点 O(log n)，实现相对简单。

#### 核心结构
```cpp
struct TimerNode {
    int id;              // fd
    TimeStamp expires;   // 过期时间点
    TimeoutCallBack cb;  // 回调（通常是 CloseConn_）
    bool operator<(const TimerNode& t) { return expires < t.expires; }
};

class HeapTimer {
    vector<TimerNode> heap_;               // 小根堆
    unordered_map<int, size_t> ref_;       // fd → 堆索引（O(1)定位）
};
```

#### 堆操作复杂度

| 操作 | 方法 | 复杂度 |
|------|------|--------|
| 添加定时器 | `add()` | O(log n) — 插入末尾 + siftup 上浮 |
| 刷新超时 | `adjust()` | O(log n) — ref_ 找位置 → 更新 → 上浮/下沉 |
| 执行过期回调 | `doWork(id)` | O(log n) — 回调 + 删除节点 |
| 获取最近过期时间 | `GetNextTick()` | O(1) — 取堆顶 |
| 清理所有过期 | `tick()` | O(k log n) — 循环弹出过期节点 |

#### 上浮/下沉算法
```cpp
void siftup_(size_t i) {
    while(i > 0) {
        size_t parent = (i - 1) / 2;
        if(heap_[parent] < heap_[i]) break;  // 父更小，满足堆性质
        SwapNode_(i, parent);  // 交换
        ref_[heap_[i].id] = i;  // 更新 ref 映射
        i = parent;
    }
}
```

### 6.2 双指针缓冲区（Buffer）

#### 内存布局
```
vector<char> buffer_:
  [已读废弃 | ★可读数据★ | 可写空间 ]
   ↑ BeginPtr_ ↑readPos_ ↑writePos_

  PrependableBytes = readPos_ - 0          (前部可回收)
  ReadableBytes    = writePos_ - readPos_   (待读取)
  WritableBytes    = size() - writePos_    (剩余可写)
```

#### readv 分散读（⭐核心技巧）
```cpp
ssize_t Buffer::ReadFd(int fd, int* Errno) {
    char extraBuff[65535];  // 栈上临时缓冲区 64KB
    struct iovec iov[2];
    iov[0].iov_base = BeginWrite(); iov[0].iov_len = WritableBytes();  // buffer 自身
    iov[1].iov_base = extraBuff;     iov[1].iov_len = sizeof(extraBuff); // 栈上空间
    
    const ssize_t len = readv(fd, iov, 2);  // 一次系统调用分散读到两处！
    
    if(len <= WritableBytes()) {
        writePos_ += len;  // 全部装进 buffer
    } else {
        writePos_ = buffer_.size();
        Append(extraBuff, len - WritableBytes());  // 超出的部分追加进来
    }
}
// 目的：确保 ET 模式下一次性读完 socket 缓冲区的所有数据
```

#### MakeSpace_ 空间调整策略
```cpp
void MakeSpace_(size_t len) {
    if(WritableBytes() + PrependableBytes() < len) {
        buffer_.resize(writePos_ + len + 1);  // 不够 → 扩容
    } else {
        copy(BeginPtr_+readPos_, BeginPtr_+writePos_, BeginPtr_());  // 够 → 数据前移
        readPos_ = 0; writePos_ = readable;
    }
}
```

### 6.3 有限状态机（HTTP 解析）

#### 状态定义
```
REQUEST_LINE → HEADERS → BODY → FINISH
     ↑ 解析请求行    ↑ 逐行解析头部   ↑ 解析body   ↑ 完成
     ↓ 遇到 \r\n    ↓ 遇到空行      ↓ body读完
```

#### URL 百分号解码
```
%20 → ' ' (空格)
%3D → '='
%26 → '&'
%XX → ConverHex(X)*16 + ConverHex(x)
```

### 6.4 哈希表应用汇总

| 哈希表 | Key | Value | 用途 |
|--------|-----|-------|------|
| `header_` | string | string | HTTP 请求头键值对 |
| `post_` | string | string | POST 表单参数 |
| `SUFFIX_TYPE` | string | string | 文件后缀 → MIME 类型 |
| `CODE_STATUS` | int | string | 状态码 → 描述 |
| `DEFAULT_HTML` | string | (集合) | 特殊页面路径集合 |
| `users_` | int | HttpConn | fd → 连接对象 |
| `ref_` | int | size_t | fd → 堆索引 |

---

## 七、数据库

### 7.1 MySQL C API 核心流程

```c
// 1. 初始化 + 连接
MYSQL* sql = mysql_init(NULL);
sql = mysql_real_connect(sql, host, user, pwd, dbName, port, NULL, 0);

// 2. 执行查询
mysql_query(sql, "SELECT username,password FROM user WHERE username='xxx'");

// 3. 获取结果
MYSQL_RES* res = mysql_store_result(sql);
while(MYSQL_ROW row = mysql_fetch_row(res)) {
    printf("user=%s, pwd=%s\n", row[0], row[1]);
}

// 4. 释放
mysql_free_result(res);
```

### 7.2 连接池设计

```
SqlConnPool（单例）:
┌────────────────────────────┐
│  connQue_: queue<MYSQL*>    │  连接队列
│  semId_: 信号量（可用数）    │  原子计数
│  mtx_: 互斥锁               │  保护队列
│  MAX_CONN_: 最大连接数       │
└──────────────┬─────────────┘
               │
   GetConn()   │   FreeConn()
   (P操作)     │   (V操作)
     ▼         │     ▼
  业务线程获取 │ 业务线程归还
```

**关键点**：
- 启动时预创建 N 个连接（Init 时循环 mysql_real_connect）
- GetConn：`sem_wait` → `lock` → pop → 返回
- FreeConn：`lock` → push → `sem_post`
- SqlConnRAII 保证连接一定归还

---

## 八、项目架构与性能优化

### 8.1 Reactor 多线程完整架构

```
                    WebServer 进程
  ┌──────────────────────────────────────────┐
  │           Main Thread (Reactor)          │
  │  epoll_wait() → 事件分发                │
  │  DealListen / DealRead / DealWrite       │
  │         │         │          │           │
  │         ▼         ▼          ▼           │
  │   AddClient  ThreadPool  ThreadPool       │
  └──────────────────────────────────────────┘
                         │
  ┌──────────────────────▼──────────────────┐
  │              ThreadPool (N workers)       │
  │  Worker1  Worker2  Worker3 ...            │
  │    └──────────┬───────────┘              │
  │         Task Queue (阻塞队列)             │
  └──────────────────────────────────────────┘
  
辅助组件：HeapTimer / SqlConnPool / Epoller / Log
数据结构：unordered_map<int, HttpConn> users_
```

### 8.2 EPOLLONESHOT — 避免多线程竞争

```
问题：同一 fd 的可读事件可能唤醒两个工作线程 → 数据竞争
解决：注册事件时加上 EPOLLONESHOT
  → 事件触发后内核自动禁用该 fd 的此事件
  → 处理完毕后必须重新 ModFd 注册
  → 保证同一 fd 同一时间只被一个线程处理

配置：connEvent_ = EPOLLONESHOT | EPOLLRDHUP | (EPOLLET?)
```

### 8.3 定时器与 epoll_wait 联动

```cpp
void WebServer::Start() {
    while(!isClose_) {
        // 1. 获取最近定时器超时时间
        int timeMS = (timeoutMS_ > 0) ? timer_->GetNextTick() : -1;
        
        // 2. epoll_wait 使用定时器超时作为 timeout
        int eventCnt = epoller_->Wait(timeMS);
        
        // 3. 处理所有就绪事件...
        
        // 4. epoll_wait 超时返回后处理过期连接
        timer_->tick();  // 执行 CloseConn_ 回调
    }
}
```

### 8.4 异步日志架构

```
业务线程 LOG_INFO("msg") → BlockDeque::push_back (微秒级)
                                          │
                              异步写线程 pop (阻塞等待)
                                          │
                                    fputs(str, fp) (磁盘写入)
                                          │
                                    log/2026-04-21.log

日志轮转：跨天或超 MAX_LINES(50000) 行时自动创建新文件
```

---

## 九、构建工具与调试

### 9.1 Makefile

```makefile
CXX = g++
CXXFLAGS = -std=c++14 -O2 -Wall -pthread
MYSQL_INC = /usr/include/mysql
MYSQL_LIB = /usr/lib/x86_64-linux-gnu
SRCDIR = code
TARGET = bin/server

SRCS = $(shell find $(SRCDIR) -name '*.cpp')
OBJS = $(patsubst $(SRCDIR)/%.cpp,build/%.o,$(SRCS))

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ -L$(MYSQL_LIB) -lmysqlclient -lpthread

build/%.o: code/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -I$(MYSQL_INC) -c $< -o $@

clean:
	rm -rf build/ $(TARGET)
```

### 9.2 常用调试命令

```bash
# 编译运行
cd code && make clean && make && ./server &

# 功能测试
curl http://localhost:1316/                          # 首页
curl http://localhost:1316/login.html               # 登录页
curl http://localhost:1316/images/profile-image.jpg # 图片
curl -X POST -d "user=test&pwd=123" http://localhost:1316/register  # 注册

# 压力测试（webbench）
./webbench-1.5/webbench -c 1000 -t 10 http://localhost:1316/
# 目标：QPS >= 10000，0 failed requests

# 内存泄漏检测
valgrind --leak-check=full ./bin/server
# 期望输出：All heap blocks were freed -- no leaks are possible

# 调试 GDB
gdb ./server
> break main
> run
> bt (查看调用栈)
> p users_[fd] (查看连接对象)
```

### 9.3 常见问题排查

| 问题 | 可能原因 | 解决方案 |
|------|---------|---------|
| 端口被占用 | 上次进程未退出 | `killall server` 或改端口 |
| MySQL 连接失败 | 密码错误/服务未启动 | 检查 `systemctl status mysql` |
| 静态资源 404 | resources 路径不对 / **路径解析 bug** | 确认 resources 在工作目录下；检查 ParsePath_() |
| ET 数据不完整 | 未循环读完 | read 必须用 while + EAGAIN 判断 |
| 线程池任务丢失 | 任务抛异常 | try-catch 保护任务执行 |
| 定时器不生效 | timeoutMS 设为 0 | 确保 timeoutMS > 0 |

---

## 📋 面试高频考点速查

| # | 考点 | 本项目体现 | 一句话总结 |
|---|------|-----------|-----------|
| 1 | **Epoll vs Select/Poll** | Epoller 类封装 | Epoll O(1)、无需每次拷贝 fd 集、支持 ET |
| 2 | **ET vs LT** | connEvent_ 配置 | ET 更高效但必须循环读写至 EAGAIN |
| 3 | **Reactor 模式** | WebServer::Start() 主循环 | 主线程 I/O 多路复用分发 + 线程池处理业务 |
| 4 | **EPOLLONESHOT** | connEvent_ 标志 | 保证同一 fd 同一时刻只被一个线程处理 |
| 5 | **线程池设计** | ThreadPool 类 | 固定大小线程 + 阻塞任务队列 + 条件变量通知 |
| 6 | **RAII** | SqlConnRAII 类 | 构造获取资源、析构释放资源，防止泄漏 |
| 7 | **单例模式** | SqlConnPool/Log | C++11 局部静态变量保证线程安全 |
| 8 | **mmap 零拷贝** | HttpResponse::AddContent_ | 文件映射到用户空间，减少一次内核拷贝 |
| 9 | **readv 分散读** | Buffer::ReadFd | buffer + 栈空间一次系统调用读完 socket 数据 |
| 10 | **HTTP 状态机** | HttpRequest::parse() | REQUEST_LINE → HEADERS → BODY → FINISH |
| 11 | **正则表达式** | ParseRequestLine_ / ParseHeader_ | regex_match 提取 method/path/headers |
| 12 | **连接池** | SqlConnPool + 信号量 | 预创建 N 连接，sem_wait/post 原子获取/归还 |
| 13 | **小根堆定时器** | HeapTimer 类 | O(1) 获取最近过期节点，O(log n) 调整 |
| 14 | **生产者-消费者** | ThreadPool / Log 异步队列 | mutex + condition_variable 同步 |
| 15 | **双指针缓冲区** | Buffer 类 | readPos_/writePos_ 管理 vector<char> 的读写区域 |
| 16 | **原子操作** | userCount / readPos_/writePos_ | atomic 替代锁，减少竞争开销 |
| 17 | **Keep-Alive** | HttpConn::IsKeepAlive() | 长连接复用 TCP，减少握手开销 |
| 18 | **MIME 类型映射** | SUFFIX_TYPE unordered_map | 文件后缀 → Content-Type 自动识别 |

---

> *文档覆盖了 WebServer 项目涉及的 Linux 系统编程、网络编程、C++ 技术、多线程、设计模式、数据结构、数据库、架构优化等全部核心知识点。适合作为面试复习手册和项目学习指南。*