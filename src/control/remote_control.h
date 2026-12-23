#ifndef ALOOP_REMOTE_CONTROL_H
#define ALOOP_REMOTE_CONTROL_H

#include <functional>
#include <string>

namespace aloop {

class RemoteControl {
public:
    void start(int udpPort, std::function<std::string()> currentToken);
    void stop();

    int fd() const;
    void poll();

private:
    std::function<std::string()> currentToken_;
};

}
#endif
