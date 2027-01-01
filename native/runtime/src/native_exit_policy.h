// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <mutex>
#include <cstdint>
namespace nx {
class NativeExitPolicy{
 mutable std::mutex mutex;bool locked=false,requested=false;uint32_t termination_result=0;
public:
 bool lock_exit(){std::lock_guard guard(mutex);if(requested)return true;locked=true;return false;}
 bool unlock_exit(){std::lock_guard guard(mutex);locked=false;return requested;}
 bool request_close(){std::lock_guard guard(mutex);requested=true;return !locked;}
 void set_termination_result(uint32_t value){std::lock_guard guard(mutex);termination_result=value;}
 uint32_t termination_status()const{std::lock_guard guard(mutex);return termination_result;}
 uint32_t process_status(uint32_t requested_status)const{std::lock_guard guard(mutex);return requested_status?requested_status:termination_result;}
 bool is_locked()const{std::lock_guard guard(mutex);return locked;}
};
inline NativeExitPolicy& native_exit_policy(){static NativeExitPolicy value;return value;}
}
