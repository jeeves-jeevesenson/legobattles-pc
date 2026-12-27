// Reduce model supersampling when rendering the extra raster can't sustain
// real time. Hold the lower ceiling until magnification or map size changes.
// Never speed the guest up, alter visibility, or change the field of view.
static int model_limit = 4, model_w = 0, model_h = 0, model_previous = 0, model_pressure = 0,
           model_current = 1;
static uint64_t model_last = 0;
static bool perf_turbo = false;
static int model_budget(int n, int w, int h) {
    if (w != model_w || h != model_h || model_previous != n || !lb_auto_quality()) {
        model_limit = 4;
        model_pressure = 0;
        model_last = 0;
        model_w = w;
        model_h = h;
        model_previous = n;
    }
    return model_current = std::min(n, model_limit);
}
static void model_tick(bool active) {
    const auto now = SDL_GetPerformanceCounter();
    if (active && lb_auto_quality() && !perf_turbo && model_current > 1 && model_last) {
        // Forgive a late frame paired with a fast one and occasional hitches.
        const double ms = (now - model_last) * 1000. / SDL_GetPerformanceFrequency();
        model_pressure = std::max(0, model_pressure + (int)std::lround(std::min(ms, 45.) - 17.5));
        if (model_pressure >= 110) {
            model_limit = model_current - 1;
            model_pressure = 0;
            std::fprintf(stderr, "[quality] lowered 3D ceiling to %dx at %dx%d to keep pace\n",
                         model_limit, model_w, model_h);
        }
    } else
        model_pressure = 0;
    model_last = active && !perf_turbo ? now : 0;
}
static unsigned perf_generated = 0;
extern "C" unsigned qol_pans() { return perf_generated; }
extern "C" int qol_model_max() { return model_current; }
