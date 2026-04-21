#include"buffer.h"

Buffer::Buffer(int initBUfferSize):buffer_(initBUfferSize),readPos_(0),writePos_(0){}


size_t Buffer::WriteableBytes() const
{
    return buffer_.size()-writePos_;
}

size_t Buffer::ReadableBytes() const
{
    return writePos_-readPos_;
}

size_t Buffer::PrependableBytes() const
{
    return readPos_;
}

const char *Buffer::Peek() const
{
    return BeginPtr()+readPos_;
}

void Buffer::EnsureWriteable(size_t len)
{
    if(WriteableBytes()<len){
        makeSpace(len);
    }
    assert(WriteableBytes()>=len);
}

void Buffer::HasWritten(size_t len)
{
    writePos_+= len;
}

void Buffer::Retrieve(size_t len)
{
    assert(len <= ReadableBytes());
    readPos_+=len;
}

void Buffer::RetrieveUntil(const char *end)
{
    assert(Peek()<=end);
    Retrieve(end-Peek());
}

void Buffer::RetrieveAll()
{
    bzero(&buffer_[0],buffer_.size());
    readPos_=0;
    writePos_=0;
}

std::string Buffer::RetrieveAllToStr()
{
    std::string str(Peek(),ReadableBytes());
    RetrieveAll();
    return str;
}

const char *Buffer::BeginPtrWriteConst() const
{
    return BeginPtr()+writePos_;
}

char *Buffer::BeginWrite()
{
    return BeginPtr()+writePos_;
}

void Buffer::Append(const std::string &str)
{
    Append(str.data(),str.length());
}

void Buffer::Append(const char *str, size_t len)
{
    assert(str);
    EnsureWriteable(len);
    std::copy(str,str+len,BeginWrite());
    HasWritten(len);
}

void Buffer::Append(const void *data, size_t len)
{
    assert(data);
    Append(static_cast<const char*>(data) ,len);
}

void Buffer::Append(const Buffer &buff)
{
    Append(buff.Peek(),buff.ReadableBytes());
}

ssize_t Buffer::Readfd(int fd, int *saveErrno)
{
    char buff[65535];
    struct iovec iov[2];
    const size_t writeable = WriteableBytes();
    iov[0].iov_base = BeginPtr()+writePos_;
    iov[0].iov_len = writeable;
    iov[1].iov_base = buff;
    iov[1].iov_len = sizeof(buff);

    const ssize_t len = readv(fd,iov,2);
    if(len<0)
    {
        *saveErrno = errno;
    }else if(static_cast<size_t>(len)<writeable)
    {
        writePos_+=len;
    }else
    {
        writePos_=buffer_.size();
        Append(buff,len-writeable);
    }

    return len;
}

ssize_t Buffer::writefd(int fd, int *saveErrno)
{
    size_t readSize = ReadableBytes();
    ssize_t len = write(fd,Peek(),readSize);
    if(len<0){
        *saveErrno = errno;
        return len;
    }
    readPos_+=len;
    return len;
}

char *Buffer::BeginPtr()
{
    return &*buffer_.begin();
}

const char *Buffer::BeginPtr() const
{
    return &*buffer_.begin();
}

void Buffer::makeSpace(size_t len)
{
    if((WriteableBytes()+PrependableBytes())<len)
    {
        buffer_.resize(writePos_+len+1);
    }else
    {
        size_t readable = ReadableBytes();
        std::copy(BeginPtr()+readPos_,BeginPtr()+writePos_,BeginPtr());
        readPos_ = 0;
        writePos_ = readPos_+readable;
        assert(readable == ReadableBytes());
    }
}
