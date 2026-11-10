#include "TestSupport.h"
#include "Arduino_DataBus.h"
#include <array>

namespace Reference {
#include "YCbCr2RGB.h"
}

template <typename T, size_t N>
static void sameTable(const SmallTvGfx::ProgmemTable<T, N>& actual, const T (&reference)[N]) {
    static_assert(sizeof(actual) == sizeof(reference), "Flash table layout must preserve every value");
    const auto reads = gfxFlashReads;
    for (size_t i = 0; i < N; ++i) CHECK(actual[i] == reference[i]);
    CHECK(gfxFlashReads == reads + N);
}

class CaptureBus final : public Arduino_DataBus {
   public:
    std::array<uint8_t, 8> data{};
    size_t count = 0;
    bool overflow = false;
    bool begin(int32_t, int8_t) override { return true; }
    void beginWrite() override {}
    void endWrite() override {}
    void writeCommand(uint8_t) override {}
    void writeCommand16(uint16_t) override {}
    void writeCommandBytes(uint8_t*, uint32_t) override {}
    void write(uint8_t value) override { if (count < data.size()) data[count++] = value; else overflow = true; }
    void write16(uint16_t) override {}
    void writeRepeat(uint16_t, uint32_t) override {}
    void writeBytes(uint8_t*, uint32_t) override {}
    void writePixels(uint16_t*, uint32_t) override {}
};

static uint16_t referenceColor(uint8_t y, uint8_t cb, uint8_t cr) {
    const int luminance = Reference::Y2I16[y];
    return Reference::CLIPRBE[luminance + Reference::CR2R16[cr]] |
           Reference::CLIPGBE[luminance - Reference::CB2G16[cb] - Reference::CR2G16[cr]] |
           Reference::CLIPBBE[luminance + Reference::CB2B16[cb]];
}
static void tests() {
#define SAME(name) sameTable(name, Reference::name)
    SAME(Y2I16); SAME(CR2R16); SAME(CR2G16); SAME(CB2G16); SAME(CB2B16);
    SAME(CLIPR); SAME(CLIPG); SAME(CLIPB); SAME(CLIPRBE); SAME(CLIPGBE); SAME(CLIPBBE);
#undef SAME
    CaptureBus bus;
    const auto reads = gfxFlashReads;
    for (unsigned cb = 0; cb < 256; ++cb) {
        for (unsigned cr = 0; cr < 256; ++cr) {
            for (unsigned y = 0; y < 256; ++y) {
                uint8_t lum[] = {static_cast<uint8_t>(y), static_cast<uint8_t>(255-y),
                                 static_cast<uint8_t>(y+1), static_cast<uint8_t>(y+127)};
                uint8_t blue = cb, red = cr;
                bus.count = 0; bus.overflow = false;
                bus.writeYCbCrPixels(lum, &blue, &red, 2, 2);
                CHECK(!bus.overflow && bus.count == bus.data.size());
                for (size_t pixel = 0; pixel < 4; ++pixel) {
                    const uint16_t actual = bus.data[2*pixel] | (static_cast<uint16_t>(bus.data[2*pixel+1]) << 8);
                    CHECK(actual == referenceColor(lum[pixel], cb, cr));
                }
            }
        }
    }
    CHECK(gfxFlashReads > reads);
    std::printf("  matched 16777216 YCbCr combinations / 67108864 pixels using actual Arduino_DataBus.cpp\n");
}
int main() { return runTests(tests, "flash-backed GFX tables/exact colors/pixel order"); }
