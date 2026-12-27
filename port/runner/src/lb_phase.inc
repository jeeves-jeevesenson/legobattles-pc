// Display-space interpolation of short pixel runs. The two frames have to
// agree about colour order or have closely matching opaque outlines.
// Place each matching boundary halfway between its two measured positions.
// The doubled X coordinates preserve half-pixel shifts without mixing colours.
// Keep uncertain rows, alpha gaps, and bars at the exact incoming samples.
static bool phase_between(const uint32_t* a, const uint32_t* b, int w, int h, int skip,
                          std::vector<uint32_t>& out) {
    out.resize(2 * w * h);
    int rows = 0, changed = 0;
    for (int y = 0; y < h; ++y, a += w, b += w) {
        auto* line = out.data() + 2 * y * w;
        for (int i = 0; i < w; ++i)
            line[2 * i] = line[2 * i + 1] = b[i];
        if (y < skip || !std::memcmp(a, b, w * sizeof(*a)))
            continue;
        int i = 0, j = 0, delta = 0;
        uint32_t scratch[96];
        while (i < w && j < w && a[i] == b[j]) {
            const auto v = a[i];
            int l = i + j;
            while (i < w && a[i] == v)
                ++i;
            while (j < w && b[j] == v)
                ++j;
            if (abs(j - i) > 3) {
                delta = 0;
                break;
            }
            while (l < i + j) {
                scratch[l] = v;
                delta += v != line[l];
                ++l;
            }
        }
        if (i != w || j != w) {
            // Details sometimes change inside the outline. Match each
            // continuous opaque run only if the number, position and
            // length of the runs still agree closely. Resample from the
            // incoming pixels so details never dissolve or leave a trail.
            std::fill_n(scratch, 2 * w, 0u);
            delta = i = j = 0;
            for (;;) {
                while (i < w && !a[i])
                    ++i;
                while (j < w && !b[j])
                    ++j;
                if (i == w || j == w) {
                    if (i != j)
                        delta = 0;
                    break;
                }
                int l = i, r = j;
                while (i < w && a[i])
                    ++i;
                while (j < w && b[j])
                    ++j;
                if (abs(r - l) > 2 || abs(i - j) > 2 || abs((j - r) - (i - l)) > 2 ||
                    ((i - l < 3 || j - r < 3) && (l != r || i != j))) {
                    delta = 0;
                    break;
                }
                const int wide = i + j - l - r;
                for (int t = 0; t < wide; ++t) {
                    int x = l + r + t;
                    scratch[x] = b[r + (2 * t + 1) * (j - r) / (2 * wide)];
                    delta += scratch[x] != line[x];
                }
            }
        }
        if (!delta)
            continue;
        std::memcpy(line, scratch, 2 * w * sizeof(*line));
        changed += delta;
        ++rows;
    }
    // Isolated changed dots look like shimmer rather than motion.
    if (rows < 3 || changed < 10) {
        out.clear();
        return false;
    }
    return true;
}
