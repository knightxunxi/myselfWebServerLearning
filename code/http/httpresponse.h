#ifndef HTTPRESPONSE_H
#define HTTPRESPONSE_H

#include<unordered_map>
#include<fcntl.h>
#include<unistd.h>
#include<sys/stat.h>
#include<sys/mman.h>

#include"../buffer/buffer.h"
#include"../log/log.h"
//HTTP响应类,用于生成HTTP响应

class HttpResponse{
public:
    HttpResponse();
    ~HttpResponse();

    void Init(const std::string& srcDir , std::string&path ,bool isKeepAlive = false,int code =-1);

    void MakeResponse(Buffer& buff);
    void UnmapFile();
    char* File();
    size_t FileLen() const;
    void ErrorContent(Buffer& buff,std::string message);
    int Code()const{return code_;}


private:

    void AddStateLine_(Buffer &buff);
    void AddHeader_(Buffer &buff);
    void AddContent_(Buffer &buff);
    void ErrorHtml_();
    std::string GetFileType_();


    int code_;//http状态码
    bool isKeepAlive_;//是否保持连接

    std::string path_;//请求路径
    std::string srcDir_;//资源目录文件 

    char* mmFile_;//内存映射文件指针
    struct  stat mmFilestat_;//文件状态信息

    static const std::unordered_map<std::string,std::string> SUFFIX_TYPE;//文件后缀与MIMe类型映射
    static const std::unordered_map<int ,std::string> CODE_STATUS;//http状态码与状态描述
    static const std::unordered_map<int ,std::string> CODE_PATH;//错误状态码与对应html文件路径


};






#endif