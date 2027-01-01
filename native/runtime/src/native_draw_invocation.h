// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace nx::nvn {
struct DrawInvocation { bool active=false,indexed=false;int32_t count=0,instances=0,base=0; };
inline thread_local DrawInvocation current_draw_invocation;
struct DrawInvocationScope {
    DrawInvocation previous=current_draw_invocation;
    explicit DrawInvocationScope(DrawInvocation value){current_draw_invocation=value;}
    ~DrawInvocationScope(){current_draw_invocation=previous;}
};
}
