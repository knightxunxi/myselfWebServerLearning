#ifndef LOG_H
#define LOG_H

#include<string>
#include<thread>
#include<mutex>
#include<sys/time.h>
#include<string.h>
#include<stdarg.h>// vastart va_end
#include<sys/stat.h>   //mkdir
#include<assert.h>

#include"blockqueue.h"
#include"../buffer/buffer.h"


class Log{
public:

    void init(int level ,const char* path="./log",
            const char* suffix = ".log",
            int maxQueueCapacity = 1024);//初始化日志系统

    static Log* Instance();//获取日志单例

    static void FlushLogThread();//刷新日志线程

    void write(int level,const char* fomat,...);//写入日志... 可变参数

    void flush();//刷新日志缓冲区

    int GetLevel();//获取日志等级

    void SetLevel(int level);//设置日志等级
    bool IsOpen(){return isOpen_;}

private:
    Log();
    void AppendLogLevelTitle(int level);
    virtual ~Log();
    void AsyncWrite();

private:
    static const int LOG_PATH_LEN = 256;
    static const int LOG_NAME_LEN = 256;
    static const int MAX_LINES = 50000;

    const char* path_;
    const char* suffix_;

    int MAX_LINES_;

    int lineCount_;
    int toDay_;

    bool isOpen_;

    Buffer buff_;
    int level_;
    bool isAsync_;

    FILE *fp_;
    std::unique_ptr<BlockDeque<std::string>> deque_;
    std::unique_ptr<std::thread> writeThread_;
    std:: mutex mtx_;

};

#define LOG_BASE(level,fomat,...)\
    do{\
        Log* log = Log::Instance();\
        if(log->IsOpen()&&log->GetLevel()<=level){\
            log->write(level,fomat,##__VA_ARGS__);\
            log->flush();\
        }\
    }while(0);

#define LOG_DEBUG(format, ...) do {LOG_BASE(0, format, ##__VA_ARGS__)} while(0);
#define LOG_INFO(format, ...) do {LOG_BASE(1, format, ##__VA_ARGS__)} while(0);
#define LOG_WARN(format, ...) do {LOG_BASE(2, format, ##__VA_ARGS__)} while(0);
#define LOG_ERROR(format, ...) do {LOG_BASE(3, format, ##__VA_ARGS__)} while(0);

#endif//LOG_H