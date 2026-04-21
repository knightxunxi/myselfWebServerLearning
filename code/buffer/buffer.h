
#ifndef BUFFER_H
#define BUFFER_H

#include<cstring>
#include<iostream>
#include<vector>
#include<unistd.h>
#include<assert.h>
#include<sys/uio.h>
#include<atomic>


class Buffer
{

public:
    Buffer(int initBUfferSize = 1024);//设置初始缓冲区大小默认为1024
    ~Buffer()=default;

    size_t WriteableBytes() const;//缓存中还可写入的字节数
    size_t ReadableBytes() const;//缓存中还未读取的字节数
    size_t PrependableBytes() const;//缓存中已读取可回收的字节数

    const char* Peek() const;//获取当前读取指针的位置-不移动指针

    void EnsureWriteable(size_t len);//确保可写如len
    void HasWritten(size_t len);//通知缓冲区写入的len
    void Retrieve(size_t len);//从缓冲区取回长度为len的数据
    void RetrieveUntil(const char* end);//从缓冲区取数据直到指定位置
    void RetrieveAll();//将缓冲区的数据全部取出
    std::string RetrieveAllToStr();//将所有数据取出并转换为字符串

    const char* BeginPtrWriteConst () const;//获取当前写入位置的常量指针
    char* BeginWrite();//获取当前写入位置的指针

    void Append(const std::string &str);//将字符串追加到缓冲区
    void Append(const char* str,size_t len);//将字符数组追加到缓冲区
    void Append(const void* data, size_t len);//将任意类型的数据追加
    void Append(const Buffer &buff);//将另一个缓冲区的数据追加到当前缓冲区

    ssize_t Readfd(int fd, int* Errno);
    ssize_t writefd(int fd, int* Errno);
    

private:
    char* BeginPtr();//获取指向缓冲区初始位置的指针
    const char* BeginPtr() const;//获取指向缓冲区起始为在位置的常量指针

    void makeSpace(size_t len);//对缓冲区进行扩容


    std::vector<char> buffer_;//buffer实体
    std::atomic<std::size_t> readPos_;//读取区的前部位置
    std::atomic<std::size_t> writePos_;//可写区的前部位置
};




#endif //BUFFER_H