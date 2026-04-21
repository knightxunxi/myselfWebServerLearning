#ifndef HTTPREQUEST_H
#define HTTPREQUEST_H

#include<unordered_map>
#include<unordered_set>
#include<algorithm>
#include<string>
#include<regex>
#include<errno.h>
#include<mysql/mysql.h>

#include"../buffer/buffer.h"
#include"../log/log.h"
#include"../pool/sqlconnpool.h"
#include"../pool/sqlconnRAII.h"

class HttpRequest{
public:
    //解析状态枚举
    enum PARSE_STATE{
        REQUEST_LINE,//解析请求行
        HEADERS,//解析头部
        BODY,//解析主体
        FINISH,//解析完成
    };
    //http处理结果码枚举
    enum HTTP_CODE{
        NO_REQUEST = 0,//无请求
        GET_REQUEST,//获取请求成功
        BAD_REQUEST,//错误请求
        NO_RESOURSE,//资源不存在
        FORBIDDENT_REQUEST,//禁止访问
        FILE_REQUEST,//文件请求
        INTERNAL_ERROR,//内部错误
        CLOSED_CONNECTION,//连接关闭
    };

    HttpRequest(){Init();}
    ~HttpRequest()= default;

    void Init();
    bool parse(Buffer &buff);
    std::string path() const;
    std::string& path();
    std::string method()const;
    std::string version() const;
    std::string GetPost(const std::string & key) const;
    std::string GetPost(const char* key)const;
    bool IsKeepAlive()const;


private:

    bool ParseRequestLine_(const std::string& line);
    void ParseHearder_(const std::string& line);
    void ParseBody_(const std::string& line);

    void ParsePath_();
    void ParsePost_();
    void ParseFromUrlencoded_();

    static bool UserVerify(const std::string& name,const std::string&pwd, bool isLogin);

    PARSE_STATE state_;
    std::string method_,path_,version_,body_;
    std::unordered_map<std::string,std::string> header_;
    std::unordered_map<std::string,std::string> post_;

    static const std::unordered_set<std::string> DEFAULT_HTML;
    static const std::unordered_map<std::string,int> DEFAULT_HTML_TAG;

    static int ConverHex(char ch);


};





#endif