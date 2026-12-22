#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

#include "Scene.h"
#include <windows.h>
namespace {
void valid(bool ok) {
    if (!ok)
        throw std::runtime_error("Invalid or truncated Arcglass scene.");
}
struct Archive {
    std::istream* in;
    std::ostream* out;
    size_t remaining;
    void bytes(void* address, size_t n) {
        if (!n)
            return;
        if (in) {
            valid(n <= remaining);
            remaining -= n;
            in->read(static_cast<char*>(address), n);
        } else
            out->write(static_cast<const char*>(address), n);
    }
    template<class T>
    void scalar(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&v, sizeof(v));
    }
    template<class T>
    void array(T& v, size_t limit) {
        unsigned n = unsigned(v.size());
        scalar(n);
        valid(n <= limit);
        size_t length = size_t(n) * sizeof(typename T::value_type);
        if (in) {
            valid(length <= remaining);
            v.resize(n);
        }
        bytes(v.data(), length);
    }
    void process(Model& m) {
        unsigned id = 0x34475341;
        scalar(id);
        valid(id == 0x34475341 || id == 0x33475341 || id == 0x31475341 || id == 0x32475341);
        bool modern = id != 0x31475341;
        array(m.vertices, 6000000);
        array(m.atlas, 25165824);
        valid(!m.vertices.empty() && !m.atlas.empty());
        auto map = [&](unsigned k, bool environment = false) {
            if (!k)
                return;
            valid(k < m.atlas.size());
            auto h = m.atlas[k];
            valid(h.x >= 1 && h.y >= 1 && h.x <= 8192 && h.y <= 8192 && floor(h.x) == h.x && floor(h.y) == h.y);
            size_t end = k + 1 + size_t(h.x) * size_t(h.y);
            valid(environment ? end == m.atlas.size() : end <= (m.environment ? m.environment : m.atlas.size()));
        };
        scalar(m.environment);
        map(m.environment, true);
        scalar(m.view);
        scalar(m.active);
        for (float f : m.view)
            valid(std::isfinite(f));
        valid(m.view[2] >= .25f && m.view[2] <= 16 && m.view[3] >= .2f && m.view[3] <= 3);
        unsigned shadows = unsigned(m.shadows) | (unsigned(m.dust) << 1) | (unsigned(m.alpine) << 2);
        scalar(shadows);
        valid(shadows <= (id == 0x34475341 ? 7u : 3u));
        m.alpine = (shadows & 4) != 0;
        m.shadows = (shadows & 1) != 0;
        m.dust = (shadows & 2) != 0;
        unsigned count = unsigned(m.parts.size());
        scalar(count);
        valid(count && count <= 100000 && m.active < count);
        if (in)
            m.parts.resize(count);
        size_t next = 0;
        for (auto& p : m.parts) {
            array(p.name, 8192);
            array(p.group, 4096);
            scalar(p.first);
            scalar(p.count);
            valid(p.first == next && p.count && p.count % 3 == 0 && p.count <= m.vertices.size() - next);
            next += p.count;
            scalar(p.surface);
            scalar(p.offset);
            if (modern) {
                scalar(p.rotation);
                scalar(p.scale);
                scalar(p.tiling);
                scalar(p.normalStrength);
                scalar(p.emissionGain);
                for (float a : {p.rotation.x, p.rotation.y, p.rotation.z})
                    valid(std::isfinite(a));
                for (float a : {p.scale.x, p.scale.y, p.scale.z})
                    valid(a >= .01f && a <= 100);
                valid(p.tiling >= .1f && p.tiling <= 16 && p.normalStrength >= 0 && p.normalStrength <= 3 &&
                      p.emissionGain >= 0 && p.emissionGain <= 12);
            }
            scalar(p.maps);
            scalar(p.emissive);
            if (id >= 0x33475341) {
                scalar(p.inputs);
                if (id == 0x34475341)
                    scalar(p.parent);
                valid(p.inputs <= 7);
            }
            map(p.emissive);
            map(p.maps.x);
            map(p.maps.y);
            map(p.maps.z);
            map(p.maps.w);
            unsigned shown = p.visible;
            scalar(shown);
            p.visible = shown != 0;
            valid(std::isfinite(p.offset.x) && std::isfinite(p.offset.y) && std::isfinite(p.offset.z));
            for (float f : p.surface.color)
                valid(std::isfinite(f));
            for (float f : p.surface.glow)
                valid(std::isfinite(f));
            valid(std::isfinite(p.surface.metal) && std::isfinite(p.surface.rough));
        }
        valid(next == m.vertices.size() && validForest(m));
        if (modern) {
            scalar(m.sparks);
            scalar(m.speed);
            scalar(m.duration);
            scalar(m.time);
            unsigned play = m.playing;
            scalar(play);
            m.playing = play != 0;
            valid(m.sparks <= 4096 && m.speed >= .1f && m.speed <= 4 && m.duration >= 0 && m.duration <= 120 &&
                  m.time >= 0 && m.time <= m.duration);
            array(m.frames, 6000000);
            valid(m.frames.size() % next == 0 &&
                  ((m.frames.empty() && m.duration == 0) || (m.duration > 0 && m.frames.size() / next >= 2)));
            for (auto& v : m.frames)
                valid(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z));
        }
        if (id >= 0x33475341) {
            array(m.influences, 6000000);
            array(m.bones, 2000000);
            array(m.second, 2000000);
            scalar(m.blend);
            valid(m.blend >= 0 && m.blend <= 1 && (m.second.empty() || m.second.size() == m.bones.size()));
            if (!m.bones.empty()) {
                valid(!m.frames.empty() && m.influences.size() == next &&
                      m.bones.size() % (m.frames.size() / next) == 0);
                auto count = m.bones.size() / (m.frames.size() / next);
                for (auto& v : m.influences)
                    valid(v.part < m.parts.size() && std::max({v.ids.x, v.ids.y, v.ids.z, v.ids.w}) < count);
            } else
                valid(m.influences.empty());
        }
        if (in) {
            valid(remaining == 0);
            for (auto& v : m.vertices)
                valid(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z) &&
                      std::isfinite(v.uv.x) && std::isfinite(v.uv.y));
        }
    }
};
} // namespace
Model readProject(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    in.exceptions(std::ios::failbit | std::ios::badbit);
    Model m;
    Archive{&in, nullptr, std::filesystem::file_size(path)}.process(m);
    return m;
}
void saveProject(const std::filesystem::path& path, Model& model) {
    auto temp = path;
    temp += L".tmp." + std::to_wstring(GetCurrentProcessId());
    try {
        std::ofstream out(temp, std::ios::binary);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        Archive{nullptr, &out, 0}.process(model);
        out.close();
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot replace destination scene.");
    } catch (...) {
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        throw;
    }
}
