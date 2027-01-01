// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
namespace nx {
class NativeHidPolicy{
 mutable std::mutex lock;bool initialized=false,disconnected=false;uint32_t supported=1,handheld=0,hold=0,players=1;std::set<uint32_t> ids{0},gone;
public:
 void initialize(uint32_t count=1){if(count<1||count>8)throw std::invalid_argument("native player count");std::lock_guard guard(lock);initialized=true;disconnected=false;players=count;gone.clear();}
 uint32_t player_count()const{std::lock_guard guard(lock);return players;}
 // The controller screen. The game asks for `least` to `most` players and opens the screen again until that many are
 // there, whatever the screen answers: so it seats the missing ones, whose controllers may follow. Returns the players.
 uint32_t seat(int least,int most){std::lock_guard guard(lock);const uint32_t need=least<1?1:least>8?8:uint32_t(least);if(players<need)players=need;for(uint32_t id=0;id<need;++id)gone.erase(id);uint32_t n=players;if(most>0&&n>uint32_t(most))n=uint32_t(most);return n<need?need:n;}
 void styles(uint32_t value){std::lock_guard guard(lock);supported=value;}
 void supported_ids(std::span<const uint32_t> value){if(value.size()>10)throw std::invalid_argument("native controller ID count");std::set<uint32_t> next;for(auto id:value){if(id>7&&id!=32)throw std::invalid_argument("native controller ID");next.insert(id);}std::lock_guard guard(lock);ids=std::move(next);}
 void handheld_mode(uint32_t value){if(value>2)throw std::invalid_argument("native handheld activation mode");std::lock_guard guard(lock);handheld=value;}
 uint32_t handheld_mode()const{std::lock_guard guard(lock);return handheld;}
 void joy_hold(uint32_t value){if(value>1)throw std::invalid_argument("native Joy-Con hold mode");std::lock_guard guard(lock);hold=value;}
 void disconnect(uint32_t id){std::lock_guard guard(lock);if(id==0)disconnected=true;gone.insert(id);}
 uint32_t style(uint32_t id)const{std::lock_guard guard(lock);return initialized&&id<players&&!gone.contains(id)&&ids.contains(id)&&(supported&1)?1:0;}
};
}
