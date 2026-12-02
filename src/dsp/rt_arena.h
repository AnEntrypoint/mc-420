#pragma once

#include <cstddef>
#include <cstdint>

namespace aloop {
namespace rtarena {

bool init(size_t bytes);
size_t capacity();
size_t used();
uint64_t fallbacks();
uint64_t allocations();

class Scope {
public:
    Scope();
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    bool m_prev;
};

}
}
