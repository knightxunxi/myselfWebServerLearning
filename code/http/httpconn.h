#ifndef HTTPCONN_H
#define HTTPCONN_H

#include<sys/types.h>
#include<sys/uio.h>
#include<arpa/inet.h>
#include<stdlib.h>
#include<errno.h>

#include"../log/log.h"
#include"../pool/sqlconnRAII.h"
#include"../buffer/buffer.h"
#include"httprequest.h"
#include"httpresponse.h"

class HttpConn{
public:
    HttpConn();
    ~HttpConn();

    void init(int sockFd,const sockaddr_in & addr);
    ssize_t read(int* saveErrno);
    ssize_t write(int* saveErrno);

    void Close();
    int GetFd() const;
    int GetPort() const;
    const char* GetIp()const ;
    sockaddr_in GetAddr()const;

    bool process();
    int ToWriteBytes(){
        return iov_[0].iov_len + iov_[1].iov_len;
    }
    bool IsKeepAlive()const {
        return request_.IsKeepAlive();
    }


    static bool  isET;
    static const char* srcDir;
    static std::atomic<int> userCount;

private:

    int fd_;//套接字文件描述符
    struct sockaddr_in addr_;//客户端地址

    bool isClose_;//连接是否已关闭

    int iovCnt_;//iov结构体数量
    struct iovec iov_[2];//用于write的iovec数组

    Buffer readBuff_;//读缓冲区
    Buffer writeBuff_;//写缓冲区

    HttpRequest request_;
    HttpResponse response_;
};






#endif