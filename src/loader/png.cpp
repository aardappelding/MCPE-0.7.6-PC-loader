#include "png.h"

#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

bool fail(std::string *err, const char *msg)
{
    if (err) *err = msg;
    return false;
}

int paeth(int a, int b, int c)
{
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

} // namespace

bool png_decode(const std::vector<unsigned char> &f, int &w, int &h, std::vector<unsigned char> &rgba,
                std::string *err)
{
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (f.size() < 8 || memcmp(f.data(), sig, 8) != 0) return fail(err, "not a PNG");

    int depth = 0, ctype = -1, interlace = 0;
    std::vector<unsigned char> idat, plte, trns;
    for (size_t pos = 8; pos + 12 <= f.size();) {
        uint32_t len = be32(&f[pos]);
        const unsigned char *type = &f[pos + 4], *data = &f[pos + 8];
        if (pos + 12 + len > f.size()) return fail(err, "truncated chunk");
        if (!memcmp(type, "IHDR", 4)) {
            w = (int)be32(data);
            h = (int)be32(data + 4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            plte.assign(data, data + len);
        } else if (!memcmp(type, "tRNS", 4)) {
            trns.assign(data, data + len);
        } else if (!memcmp(type, "IDAT", 4)) {
            idat.insert(idat.end(), data, data + len);
        } else if (!memcmp(type, "IEND", 4)) {
            break;
        }
        pos += 12 + len;
    }
    if (depth != 8) return fail(err, "only 8-bit PNGs supported");
    if (interlace) return fail(err, "interlaced PNG not supported");
    int channels;
    switch (ctype) {
    case 0: channels = 1; break; // gray
    case 2: channels = 3; break; // RGB
    case 3: channels = 1; break; // palette
    case 4: channels = 2; break; // gray + alpha
    case 6: channels = 4; break; // RGBA
    default: return fail(err, "bad color type");
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return fail(err, "bad size");

    size_t stride = (size_t)w * channels;
    std::vector<unsigned char> raw((stride + 1) * h);
    uLongf raw_len = raw.size();
    if (uncompress(raw.data(), &raw_len, idat.data(), idat.size()) != Z_OK || raw_len != raw.size())
        return fail(err, "inflate failed");

    // Unfilter in place into `img`.
    std::vector<unsigned char> img(stride * h);
    for (int y = 0; y < h; y++) {
        unsigned char ft = raw[y * (stride + 1)];
        const unsigned char *src = &raw[y * (stride + 1) + 1];
        unsigned char *dst = &img[y * stride];
        const unsigned char *up = y ? &img[(y - 1) * stride] : nullptr;
        for (size_t x = 0; x < stride; x++) {
            int a = x >= (size_t)channels ? dst[x - channels] : 0;
            int b = up ? up[x] : 0;
            int c = (up && x >= (size_t)channels) ? up[x - channels] : 0;
            int v = src[x];
            switch (ft) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: v += paeth(a, b, c); break;
            default: return fail(err, "bad filter");
            }
            dst[x] = (unsigned char)v;
        }
    }

    rgba.resize((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        const unsigned char *s = &img[i * channels];
        unsigned char *d = &rgba[i * 4];
        switch (ctype) {
        case 0: d[0] = d[1] = d[2] = s[0]; d[3] = 255; break;
        case 2: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; break;
        case 3: {
            size_t k = s[0];
            if (k * 3 + 2 >= plte.size()) return fail(err, "palette index out of range");
            d[0] = plte[k * 3]; d[1] = plte[k * 3 + 1]; d[2] = plte[k * 3 + 2];
            d[3] = k < trns.size() ? trns[k] : 255;
            break;
        }
        case 4: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; break;
        case 6: memcpy(d, s, 4); break;
        }
    }
    return true;
}

bool png_write(const std::string &path, int w, int h, const unsigned char *rgba, bool flip_y)
{
    std::vector<unsigned char> raw;
    raw.reserve((size_t)(w * 4 + 1) * h);
    for (int y = 0; y < h; y++) {
        int sy = flip_y ? h - 1 - y : y;
        raw.push_back(0);
        raw.insert(raw.end(), rgba + (size_t)sy * w * 4, rgba + (size_t)(sy + 1) * w * 4);
    }
    uLongf zlen = compressBound(raw.size());
    std::vector<unsigned char> z(zlen);
    if (compress2(z.data(), &zlen, raw.data(), raw.size(), 6) != Z_OK) return false;
    z.resize(zlen);

    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto put32 = [&](uint32_t v) { unsigned char b[4] = {(unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v}; fwrite(b, 1, 4, f); };
    auto chunk = [&](const char *type, const unsigned char *data, uint32_t len) {
        put32(len);
        fwrite(type, 1, 4, f);
        if (len) fwrite(data, 1, len, f);
        uLong crc = crc32(0, reinterpret_cast<const Bytef *>(type), 4);
        if (len) crc = crc32(crc, data, len);
        put32((uint32_t)crc);
    };
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    fwrite(sig, 1, 8, f);
    unsigned char ihdr[13] = {(unsigned char)(w >> 24), (unsigned char)(w >> 16), (unsigned char)(w >> 8), (unsigned char)w,
                              (unsigned char)(h >> 24), (unsigned char)(h >> 16), (unsigned char)(h >> 8), (unsigned char)h,
                              8, 6, 0, 0, 0};
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), (uint32_t)z.size());
    chunk("IEND", nullptr, 0);
    fclose(f);
    return true;
}
