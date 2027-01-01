// MK8D glue for the MIT-licensed BelmanteGu runtime. Game data remains private.
#include <nx/game.h>
#include <nx/runtime.h>
namespace nx {
const game::Info game::kInfo={"mk8d","Mario Kart 8 Deluxe",0x0100152000022000ull,"local.mk8d.recomp","private/mk8d",0};
void game::after_init(){}
void game::renderer_start(){}
void game::first_frame(){}
}
