// Linux offline runner. Keep Discord I/O off the emulation thread.
// The helper gets a bounded set of identifiers and aggregate counts only.
#include "lb_overlay.h"
extern "C" {
#include "runtime_arm.h"
int lb_net_local_hero();
int lb_collection_open();
}
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
bool readable(uint32_t p) { return p >= 0x02000000 && p < 0x023ffe00; }
// A camera object can outlive a battle and keep plausible coordinates.
// Check the live map and its team pool, which the engine frees on exit.
// This also works when the enhanced renderer is disabled.
bool battle_loaded() {
    const uint32_t map = bus_read_u32(0x02156CB0u);
    const uint32_t pool = bus_read_u32(0x0215540Cu);
    if (!readable(map) || !readable(pool)) return false;
    const uint32_t count = bus_read_u32(pool + 12);
    return count >= 1 && count <= 8 && readable(bus_read_u32(pool + 8))
        && bus_read_u8(map + 0x14) && bus_read_u8(map + 0x15)
        && lb_level_map_stem()[0];
}

// Read the same saved flags as F7. The Extras completion function
// (020BDB58, European release) counts only the purchasable subset.
// The portrait and map exceptions below are stock items, not purchases.
struct Progress {
    int missions = -1, kits = -1, red = -1, figures = -1, maps = -1, art = -1, awards = -1;
};
uint32_t flags(uint32_t owner, unsigned size) {
    if (!readable(owner) || bus_read_u32(owner + 4) != size) return 0;
    const uint32_t data = bus_read_u32(owner + 12);
    return readable(data) ? data : 0;
}
int bit(uint32_t data, int i) {
    return (bus_read_u8(data + i/8) >> (i%8)) & 1;
}
int count(uint32_t data, int first, int n) {
    int total = 0;
    for (int i = first; i < first + n; ++i) total += bit(data, i);
    return total;
}
Progress progress() {
    const uint32_t mgr = bus_read_u32(0x021585a8);
    if (!readable(mgr) || !bus_read_u8(0x02154e2d)) return {};
    const uint32_t a = flags(mgr + 4, 289), b = flags(mgr + 20, 289);
    const uint32_t campaigns = flags(0x02154e18, 91);
    if (!a || !b || !campaigns) return {};
    Progress p;
    p.missions = count(campaigns, 0, 90);
    p.kits = count(a, 199, 90);
    p.red = count(a, 181, 18);
    p.figures = 0;
    for (int i = 96; i <= 180; ++i) {
        if (i == 97 || i >= 106) p.figures += bit(a, i) && bit(b, i);
    }
    p.maps = count(a, 16, 14) - bit(a, 20) - bit(a, 22);
    p.art = count(a, 30, 66);
    if (bus_read_u32(0x02156d04) == 25) {
        p.awards = 0;
        for (unsigned i = 0; i < 25; ++i) {
            const uint32_t record = 0x02156dbcu + 40*i;
            const unsigned id = bus_read_u32(record);
            if (id != 9 && id != 10) p.awards += bus_read_u8(record + 39) != 0;
        }
    }
    return p;
}

struct Reporter {
    int fd = -1;
    pid_t child = -1;
    Uint64 retry = 0, next = 0;

    void close_channel() {
        if (fd >= 0) close(fd);
        fd = -1;
    }

    bool start() {
        char path[PATH_MAX], pid[32];
        const ssize_t len = readlink("/proc/self/exe", path, sizeof(path)-1);
        if (len < 1 || size_t(len) >= sizeof(path)-1) return false;
        path[len] = 0;
        auto *slash = std::strrchr(path,'/');
        constexpr char script[] = "/campaign-build/presence.py";
        if (!slash || slash-path+sizeof(script) > sizeof(path)) return false;
        std::memcpy(slash, script, sizeof(script));
        if (access(path, R_OK)) return false;
        std::snprintf(pid, sizeof(pid), "%d", int(getpid()));
        char python[] = "/usr/bin/python3", isolated[] = "-I";
        char* argv[]{python, isolated, path, pid, nullptr};
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) < 0) return false;
        posix_spawn_file_actions_t actions;
        int status = posix_spawn_file_actions_init(&actions);
        if (!status) {
            status = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
            if (!status) status = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
            if (!status) status = posix_spawn(&child, python, &actions, nullptr, argv, environ);
            posix_spawn_file_actions_destroy(&actions);
        }
        close(pair[1]);
        if (status) {
            child = -1;
            close(pair[0]);
            return false;
        }
        fd = pair[0];
        return true;
    }

    void tick() {
        const auto now = SDL_GetTicks64();
        if (now < next) return;
        next = now + 900;
        if (child > 0) {
            int status;
            pid_t result = waitpid(child, &status, WNOHANG);
            if (result > 0 || (result < 0 && errno == ECHILD)) {
                child = -1;
                close_channel();
            }
        }
        const char* override = std::getenv("LB_DISCORD");
        if (!lb_setting_discord_status() || (override && *override == '0')) {
            close_channel(); // EOF clears the status and ends the helper
            retry = 0;
            return;
        }
        if (fd < 0) {
            if (child > 0 || now < retry) return;
            retry = now + 15000;
            if (!start()) return;
        }
        const char* mode = "menus";
        const char* stem = "-";
        int hero = lb_setting_discord_hero() ? -1 : -2;
        int bricks = -1;
        unsigned generation = 0;
        const bool movie = bus_read_u8(0x021519e9u) == 1 && bus_read_u32(0x02151a18u);
        const bool battle = !movie && battle_loaded();
        if (movie) {
            mode = "movie";
        } else if (battle) {
            mode = "battle";
            generation = lb_level_map_gen();
            const char* name = lb_level_map_stem();
            // Only pass stock-shaped IDs to the helper. It resolves them via an allowlist.
            if (name && *name && std::strlen(name) <= 5 &&
                std::strspn(name,"abcdefghijklmnopqrstuvwxyz0123456789_") == std::strlen(name))
                stem = name;
            if (hero != -2 && !std::strncmp(stem, "mp", 2)) hero = lb_net_local_hero();
            LbMatchStats stats{};
            const unsigned player = bus_read_u32(0x02156A24u + 100u);
            if (player < 4 && lb_scores_player_stats(int(player), &stats))
                bricks = stats.bricks;
        }
        if (!movie && lb_collection_open()) mode = "collection";
        const auto p = progress();
        char packet[128];
        const int size = std::snprintf(packet, sizeof packet, "%s %s %d %d %d %d %u %d %d %d %d %d",
                                       mode, stem, hero, p.missions, p.kits, bricks, generation,
                                       p.red, p.figures, p.maps, p.art, p.awards);
        if (size > 0 && size < int(sizeof packet) &&
            send(fd, packet, size, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 &&
            errno != EAGAIN && errno != EINTR) close_channel();
    }
};
}

extern "C" void lb_discord_tick() {
    static Reporter reporter;
    reporter.tick();
}
