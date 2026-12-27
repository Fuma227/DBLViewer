// Smart import: in-place edit, mesh rebuild and changed animations.
// Include in viewer.h right before "static WNDPROC oldMain;".
typedef std::array<int, 2> PrimId;                 // glTF mesh, primitive

static string iClean(string n) {                   // drop Blender suffix ".001"
    size_t d = n.rfind('.');
    if (d != string::npos && d + 1 < n.size() && n.find_first_not_of("0123456789", d + 1) == string::npos) n.resize(d);
    return n;
}
// copy of the glTF with only the chosen primitives (indices of meshes and skins stay)
static Gltf iFilter(const Gltf& x, const std::set<PrimId>& keep) {
    Gltf s = x; std::set<size_t> skins;
    vector<J>& meshes = s.j.o["meshes"].a;
    for (size_t i = 0; i < meshes.size(); i++) {
        vector<J> list;
        for (size_t k = 0; k < meshes[i]["primitives"].a.size(); k++)
            if (keep.count({ (int)i, (int)k })) list.push_back(meshes[i]["primitives"].a[k]);
        meshes[i].o["primitives"].a = list;
    }
    for (const J& nd : s.j["nodes"].a)
        if (nd.has("mesh") && nd.has("skin") && !s.j["meshes"].at((size_t)nd["mesh"].n)["primitives"].a.empty()) skins.insert((size_t)nd["skin"].n);
    vector<J>& sk = s.j.o["skins"].a;
    for (size_t i = 0; i < sk.size(); i++) if (!skins.count(i)) sk[i] = J();
    return s;
}

// ---------- which animations were changed ----------
struct IAnim { std::map<string, std::array<std::pair<vector<float>, vector<float>>, 3>> bone; float len = 0; };
static IAnim iReadAnim(const Gltf& x, const J& a) {
    IAnim r;
    for (const J& c : a["channels"].a) {
        const J& s = a["samplers"].at((size_t)c["sampler"].n);
        const string& p = c["target"]["path"].s;
        int kind = p == "translation" ? 0 : p == "rotation" ? 1 : p == "scale" ? 2 : -1, n;
        if (kind < 0) continue;
        vector<float> in = x.read(s["input"], n), out = x.read(s["output"], n);
        size_t comps = kind == 1 ? 4 : 3;
        if (in.empty() || out.size() < in.size() * comps) continue;
        if (out.size() == in.size() * comps * 3) {             // cubic spline
            vector<float> v; for (size_t i = 0; i < in.size(); i++) v.insert(v.end(), out.begin() + (3 * i + 1) * comps, out.begin() + (3 * i + 2) * comps);
            out = v;
        }
        r.len = std::max(r.len, in.back());
        r.bone[iClean(x.j["nodes"].at((size_t)c["target"]["node"].n)["name"].s)][kind] = { in, out };
    }
    return r;
}
static void iSample(const std::pair<vector<float>, vector<float>>& c, const J* node, int kind, float t, float* o) {
    int n = kind == 1 ? 4 : 3;
    if (c.first.empty()) {                                     // no channel: rest value
        const char* key = kind == 0 ? "translation" : kind == 1 ? "rotation" : "scale";
        for (int k = 0; k < n; k++) o[k] = node && node->has(key) ? (float)(*node)[key].at(k).n : (kind == 2 || k == 3 ? 1.f : 0.f);
        return;
    }
    const vector<float>& in = c.first, & v = c.second;
    size_t hi = std::lower_bound(in.begin(), in.end(), t) - in.begin(), b = std::min(hi, in.size() - 1), a = b ? b - 1 : 0;
    float k = in[b] > in[a] ? std::min(std::max((t - in[a]) / (in[b] - in[a]), 0.f), 1.f) : 0, dot = 0;
    for (int i = 0; i < n; i++) dot += v[a * n + i] * v[b * n + i];
    float sign = n == 4 && dot < 0 ? -1.f : 1.f;
    for (int i = 0; i < n; i++) o[i] = v[a * n + i] * (1 - k) * sign + v[b * n + i] * k;
}
static bool iChanged(const Gltf& x, const IAnim& a, const Gltf& ref, const IAnim& b) {
    if (fabsf(a.len - b.len) > 1.5f / 30) return true;
    std::map<string, const J*> xn, rn;
    for (const J& n : x.j["nodes"].a) xn.insert({ iClean(n["name"].s), &n });
    for (const J& n : ref.j["nodes"].a) rn.insert({ iClean(n["name"].s), &n });
    std::set<string> bones;
    for (auto& kv : a.bone) bones.insert(kv.first);
    for (auto& kv : b.bone) bones.insert(kv.first);
    static const std::array<std::pair<vector<float>, vector<float>>, 3> none;
    for (const string& name : bones) {
        if (!xn.count(name) || !rn.count(name)) continue;
        auto& p = a.bone.count(name) ? a.bone.at(name) : none;
        auto& q = b.bone.count(name) ? b.bone.at(name) : none;
        for (int kind = 0; kind < 3; kind++)
            for (int f = 0; f <= (int)(b.len * 30 + .5f); f++) {
                float u[4] = { 0,0,0,0 }, v[4] = { 0,0,0,0 };
                iSample(p[kind], xn[name], kind, f / 30.f, u); iSample(q[kind], rn[name], kind, f / 30.f, v);
                if (kind == 1) { if (1 - fabsf(u[0] * v[0] + u[1] * v[1] + u[2] * v[2] + u[3] * v[3]) > 2e-5f) return true; }
                else for (int k = 0; k < 3; k++) if (fabsf(u[k] - v[k]) > 2e-3f) return true;
            }
    }
    return false;
}

// ---------- import ----------
static string importGltf(const string& path) {
    Gltf x; if (!x.load(path)) return "Cannot read glTF/GLB";
    vector<Mesh> ms = findMeshes(); if (ms.empty()) return "Open a DBL first";
    for (J& n : x.j.o["nodes"].a) if (n.has("name")) n.o["name"].s = iClean(n["name"].s);

    // 1. changed animations: compare with a fresh unpack of the untouched DBL
    struct Todo { int file, motion; size_t anim; };
    vector<Todo> todo; int unknown = 0;
    if (!x.j["animations"].a.empty() && !mdbFiles.empty()) {
        std::wstring stem = vDbl.substr(vDbl.find_last_of(L'\\') + 1); stem = stem.substr(0, stem.rfind(L'.'));
        std::wstring dir = vTemp(L"ref"); CreateDirectoryW(dir.c_str(), 0);
        string refPath = u8(dir + L"\\" + stem + L".gltf");
        Gltf ref;
        if (unpack(refPath).compare(0, 8, "Unpacked") || !ref.load(refPath)) return "NOT imported: cannot build reference animations";
        std::map<std::pair<int, int>, IAnim> orig;
        for (const J& a : ref.j["animations"].a) { int f, m; if (vClipSource(a["name"].s, f, m)) orig[{ f, m }] = iReadAnim(ref, a); }
        std::set<std::pair<int, int>> queued;
        const vector<J>& list = x.j["animations"].a;
        for (size_t i = 0; i < list.size(); i++) {
            int f, m;
            if (!vClipSource(list[i]["name"].s, f, m) || !orig.count({ f, m })) { unknown++; continue; }
            if (!queued.count({ f, m }) && iChanged(x, iReadAnim(x, list[i]), ref, orig[{ f, m }])) { queued.insert({ f, m }); todo.push_back({ f, m, i }); }
        }
    }

    // 2. which DBL mesh every primitive belongs to, and whether that mesh changed
    vector<size_t> start; vector<std::pair<size_t, Face3>> idInfo; size_t total = 0;
    vector<std::pair<size_t, std::pair<int, uint32_t>>> refs;   // id -> mesh, (vb, n)
    for (size_t i = 0; i < ms.size(); i++) {
        start.push_back(total);
        for (size_t v = 0; v < ms[i].vbs.size(); v++) for (uint32_t n = 0; n < ms[i].vbs[v].count; n++, total++) refs.push_back({ i, { (int)v, n } });
    }
    int largest = -1;
    for (size_t i = 0; i < ms.size(); i++) if (!ms[i].bones.empty() && (largest < 0 || ms[i].tris.size() > ms[largest].tris.size())) largest = (int)i;
    auto faces = [](std::set<Face3>& s, Face3 f) { std::sort(f.begin(), f.end()); if (f[0] != f[1] && f[1] != f[2]) s.insert(f); };

    vector<Tex> tex = findTextures(); std::set<int> usedTex;
    std::map<int, std::set<PrimId>> parts;              // DBL mesh -> primitives
    std::map<int, std::set<Face3>> got; std::set<int> changed, done; int lost = 0;
    for (const J& nd : x.j["nodes"].a) {
        if (!nd.has("mesh")) continue;
        int gm = (int)nd["mesh"].n; if (!done.insert(gm).second) continue;
        const J& mesh = x.j["meshes"].at((size_t)gm);
        bool skinned = nd.has("skin");
        for (size_t k = 0; k < mesh["primitives"].a.size(); k++) {
            const J& pr = mesh["primitives"].a[k]; const J& at = pr["attributes"];
            if (!pr.has("indices") || !at.has("POSITION")) continue;
            int pc, ic = 0, xc, jc = 0, wc = 0;
            vector<float> pos = x.read(at["POSITION"], pc), ix = x.read(pr["indices"], xc), idv, jn, wt;
            if (at.has("TEXCOORD_1")) idv = x.read(at["TEXCOORD_1"], ic);
            if (at.has("JOINTS_0")) { jn = x.read(at["JOINTS_0"], jc); wt = x.read(at["WEIGHTS_0"], wc); }
            auto idOf = [&](size_t v) -> long long {
                if (ic != 2 || 2 * v >= idv.size()) return -1;
                float f = idv[2 * v];
                return f >= 0 && f < total && fabsf(f - floorf(f + .5f)) <= .01f ? (long long)(f + .5f) : -1;
                };
            int target = -1;
            unsigned long long named = 0;
            const string& mn = mesh["name"].s;
            if (!skinned && sscanf(mn.c_str(), "mesh%llu", &named) == 1 && named < ms.size() && ms[named].bones.empty()) target = (int)named;
            else {
                std::map<int, int> vote;
                for (size_t v = 0; v < pos.size() / 3; v++) { long long id = idOf(v); if (id >= 0 && ms[refs[(size_t)id].first].bones.empty() != skinned) vote[(int)refs[(size_t)id].first]++; }
                int best = 0; for (auto& kv : vote) if (kv.second > best) { best = kv.second; target = kv.first; }
                if (target < 0 && skinned) target = largest;
            }
            if (target < 0) { lost++; continue; }
            parts[target].insert({ gm, (int)k });

            const J* im = 0; string name = imageName(x, pr, &im); bool known = !im;
            for (const Tex& t : tex) if (im && t.name == name) { known = true; usedTex.insert(t.index); }
            if (!known) changed.insert(target);

            Mesh& m = ms[target];
            std::map<long long, size_t> first;
            for (size_t i = 0; i + 2 < ix.size(); i += 3) {
                Face3 f;
                for (int c = 0; c < 3; c++) {
                    size_t v = (size_t)ix[i + c]; long long id = v < pos.size() / 3 ? idOf(v) : -1;
                    if (id < 0 || refs[(size_t)id].first != (size_t)target) { changed.insert(target); f[c] = 0; continue; }
                    f[c] = (uint32_t)id;
                    size_t o = first.insert({ id, v }).first->second;
                    for (int q = 0; q < 3; q++) if (fabsf(pos[3 * v + q] - pos[3 * o + q]) > 1e-4f) changed.insert(target);
                    // new bone that the vertex palette cannot hold -> rebuild
                    if (skinned && jc == 4 && wc == 4 && jn.size() >= 4 * v + 4 && wt.size() >= 4 * v + 4) {
                        int hi = 0; for (int q = 1; q < 4; q++) if (wt[4 * v + q] > wt[4 * v + hi]) hi = q;
                        const J& joint = x.j["skins"].at((size_t)nd["skin"].n)["joints"].at((size_t)jn[4 * v + hi]);
                        int bone = atoi(x.j["nodes"].at((size_t)joint.n)["name"].s.c_str());
                        auto it = m.pal.find(refs[(size_t)id].second); bool ok = false;
                        if (it != m.pal.end()) for (auto& s : it->second) ok |= s.second == bone;
                        if (!ok) changed.insert(target);
                    }
                }
                faces(got[target], f);
            }
        }
    }
    for (auto& kv : parts) {
        const Mesh& m = ms[kv.first];
        vector<uint32_t> first; uint32_t at = (uint32_t)start[kv.first];
        for (const VB& v : m.vbs) { first.push_back(at); at += v.count; }
        std::set<Face3> old;
        for (const Tri& t : m.tris) faces(old, { first[t.vb] + t.v[0], first[t.vb] + t.v[1], first[t.vb] + t.v[2] });
        if (old != got[kv.first]) changed.insert(kv.first);
    }

    // 3. unchanged meshes are edited in place, changed ones are rebuilt
    const Bytes backup = g;
    std::set<PrimId> same;
    for (auto& kv : parts) if (!changed.count(kv.first)) same.insert(kv.second.begin(), kv.second.end());
    string report = importInPlace(iFilter(x, same));
    reservedTex = usedTex;
    for (int target : changed) {
        vector<Mesh> now = findMeshes();
        string r = target < (int)now.size() ? rebuildMesh(iFilter(x, parts[target]), now[target]) : string("mesh lost");
        if (r.compare(0, 8, "Imported")) { g = backup; parseDbl(); return "NOT imported (mesh " + fmt("%d", target) + "): " + r; }
        report += "\r\n" + r.substr(0, r.find('\r'));
    }

    // 4. changed animations go into their MDB files (.bak is kept)
    std::map<int, vector<Todo>> byFile; for (const Todo& t : todo) byFile[t.file].push_back(t);
    int saved = 0, failed = 0;
    for (auto& kv : byFile) {
        string file = mdbFiles[kv.first].first;
        if (!loadDoc(docA, mdbFiles[kv.first].second)) { failed += (int)kv.second.size(); continue; }
        repl.clear(); int n = 0;
        for (const Todo& t : kv.second) {
            int used; Bytes donor = vDonor(x, x.j["animations"].a[t.anim], used);
            if (donor.empty()) { failed++; continue; }
            repl[t.motion] = { donor, 0, "file" }; n++;
        }
        if (!n) continue;
        Bytes out = buildMdb();
        if (!out.empty() && vBackup(wide16(file)) && writeFile(file, out.data(), out.size())) { mdbFiles[kv.first].second = out; saved += n; }
        else failed += n;
    }
    repl.clear(); docA = MdbDoc(); vDocFile = -1;
    report += fmt("\r\nMeshes rebuilt: %zu. Animations replaced: %d, failed: %d, unknown names: %d.", changed.size(), saved, failed, unknown);
    if (lost) report += fmt("\r\n%d parts skipped: join them with an existing mesh in Blender.", lost);
    return "Imported. " + report;
}
