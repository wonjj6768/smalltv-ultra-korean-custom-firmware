#pragma once
class Client {
   public:
    virtual ~Client() = default;
    virtual int available() = 0;
    virtual int read() = 0;
    virtual bool connected() = 0;
};
