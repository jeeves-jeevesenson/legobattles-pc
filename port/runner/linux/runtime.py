"""Orderly Linux shutdown for background threads in the release runner."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    src = tree / "runner/src"
    main = Source(src / "main.cpp")
    # Normal launches need neither a listening socket nor the debug pump.
    main.replace(
        "        debug_pump_start(port);",
        '        if (std::getenv("LB_LOCAL_DIAGNOSTIC")) debug_pump_start(port);',
    )
    main.replace(
        "        debug_pump_stop();",
        """        debug_pump_stop();
        extern void lb_stop_compositor();
        lb_stop_compositor();""",
    )
    debug = Source(src / "debug_server.cpp")
    # Closing a descriptor on one thread need not interrupt an in-flight
    # accept/recv on Linux. Wake the worker before waiting for its exit.
    debug.replace(
        "    CLOSESOCK(g_pump_listener);   // unblocks accept()\n"
        "    g_pump_listener = INVALID_SOCKET;",
        "    shutdown(g_pump_listener, SHUT_RDWR);",
    )
    debug.replace(
        "    if (client != INVALID_SOCKET) CLOSESOCK(client);  // unblocks recv()",
        "    if (client != INVALID_SOCKET) shutdown(client, SHUT_RDWR);",
    )
    debug.replace(
        "    if (g_pump_thread.joinable()) g_pump_thread.join();",
        """    if (g_pump_thread.joinable()) g_pump_thread.join();
    if (client != INVALID_SOCKET) CLOSESOCK(client);
    CLOSESOCK(g_pump_listener);
    g_pump_listener = INVALID_SOCKET;""",
    )
    gpu = Source(src / "gpu2d.cpp")
    gpu.replace(
        "static void lbc_loop() {",
        """static bool lbc_stopping = false;
static std::thread lbc_worker;

void lb_stop_compositor() {
    if (!lbc_worker.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(g_lbc_m);
        lbc_stopping = true;
    }
    g_lbc_cv.notify_all();
    lbc_worker.join();
}

static void lbc_loop() {""",
    )
    gpu.replace(
        "            g_lbc_cv.wait(lk, [&] { return g_lbc_gen != seen; });",
        """            g_lbc_cv.wait(lk, [&] { return lbc_stopping || g_lbc_gen != seen; });
            if (lbc_stopping) return;""",
    )
    gpu.replace(
        "    static bool started = false;\n"
        "    if (!started) { started = true; std::thread(lbc_loop).detach(); }",
        """    if (!lbc_worker.joinable()) {
        lbc_stopping = false;
        lbc_worker = std::thread(lbc_loop);
    }""",
    )
    for source in (main, debug, gpu):
        source.write()
