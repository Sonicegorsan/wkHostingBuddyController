#include "MapPolicy.h"
#include "MapSave.h"
#include "MapBuffer.h"
#include "MapEditorPolicy.h"
#include "MapImage.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>

int main(int argc, char** argv)
{
    using namespace MapPolicy;
    unsigned failures = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            std::printf("FAILED %s\n", name);
            ++failures;
        }
    };
    check(MapEditorPolicy::redistribute(2, false, 0, 18) &&
              !MapEditorPolicy::redistribute(2, true, 0, 18),
        "generated placement available in colour preview only");
    check(MapEditorPolicy::redistribute(3, false, 65, 40) &&
              !MapEditorPolicy::redistribute(3, false, 65, 0) &&
              !MapEditorPolicy::redistribute(3, false, 98, 40) &&
              !MapEditorPolicy::redistribute(1, false, 0, 18),
        "PNG placement requires native palette and nonzero actual count");
    check(MapEditorPolicy::placementStep(18, 73, 1, false, true) == 32 &&
              MapEditorPolicy::placementStep(40, 73, -1, false, true) == 32 &&
              MapEditorPolicy::placementStep(73, 73, -1, false, true) == 48,
        "PNG placement presets step from the actual count");
    check(MapEditorPolicy::placementStep(48, 73, 1, false, true) == 73 &&
              MapEditorPolicy::placementStep(0, 73, -1, false, true) == 73 &&
              MapEditorPolicy::placementStep(0, 73, -1, true, true) == 73,
        "coarse increase and reverse wrap predict the map capacity instead of 255");
    check(!MapEditorPolicy::placementStep(73, 73, 1, false, true) &&
              !MapEditorPolicy::placementStep(73, 73, 1, true, true) &&
              !MapEditorPolicy::placementStep(73, 73, 1, true, false),
        "repeated clicks, Shift and wheel cannot exceed the PNG geometry cap or wrap to zero");
    check(MapEditorPolicy::placementStep(72, 73, 1, true, true) == 73 &&
              MapEditorPolicy::placementStep(73, 73, -1, true, true) == 72 &&
              MapEditorPolicy::placementStep(18, 73, -1, false, true) == 0 &&
              !MapEditorPolicy::placementStep(0, 73, -1, false, false),
        "Shift changes one placement; coarse decrement reaches zero; wheel clamps at zero");
    check(!MapEditorPolicy::placementStep(0, 0, 1, false, true) &&
              !MapEditorPolicy::placementStep(74, 73, -1, false, true) &&
              !MapEditorPolicy::placementStep(0, 256, 1, false, true),
        "empty placement list and invalid capacity cannot produce a request");
    {
        void* placement = nullptr;
        unsigned released = 0;
        const std::vector<unsigned char> small(1920 * 696, 0x31), large(2560 * 1024, 0x42);
        auto allocate = [](size_t bytes) { return std::malloc(bytes); };
        auto release = [&](void* p) {
            if (p)
                ++released;
            std::free(p);
        };
        check(MapBuffer::prepare(placement, small.data(), small.size(), allocate, release) &&
                  placement && std::memcmp(placement, small.data(), small.size()) == 0,
            "generated to PNG prepares complete missing native placement buffer");
        check(MapBuffer::prepare(placement, large.data(), large.size(), allocate, release) &&
                  released == 1 && std::memcmp(placement, large.data(), large.size()) == 0,
            "larger received PNG replaces undersized previous placement buffer");
        auto previous = placement;
        check(!MapBuffer::prepare(
                  placement, small.data(), small.size(), [](size_t) -> void* { return nullptr; },
                  release) &&
                  placement == previous && released == 1,
            "allocation failure retains existing buffer without renderer call");
        check(!MapBuffer::prepare(placement, nullptr, small.size(), allocate, release) &&
                  !MapBuffer::prepare(placement, small.data(), 0, allocate, release) &&
                  !MapBuffer::prepare(
                      placement, small.data(), 64 * 1024 * 1024 + 1, allocate, release),
            "reject absent and oversized PNG pixel storage before allocation");
        release(placement);
    }
    State s;
    s.kind = 2;
    s.cavern = 0;
    s.subtype = 1;
    s.texture = 6;
    s.water = 25;
    s.objects = 42;
    s.bridges = 83;
    s.border = 0;
    auto water = request(Kind::Water, 25, s);
    check(water && water->command == "!water 25", "water command");
    check(!request(Kind::Water, 102, s) && !request(Kind::Objects, -1, s), "reject invalid ranges");
    auto drop = request(Kind::Water, waterDrops, s);
    check(drop && drop->command == "!water drop" && dropPercent(s) == 2,
        "native generated water drops request");
    auto falling = s;
    falling.water = 2;
    check(matches(*drop, falling), "received low water and full border confirm drops");
    falling.border = 1;
    check(matches(*drop, falling) && request(Kind::Water, waterDrops, falling),
        "native RMB selects low water even without a full border");
    check(settingReply(*drop, drop->ack) &&
              !settingReply(*drop, "Initial water level will be 25% for the next map loaded."),
        "drop announcement excludes unrelated percentage replies");
    auto tall = s;
    tall.kind = 3;
    tall.height = 1200;
    tall.water = 1;
    check(dropPercent(tall) == 1 && drops(tall), "PNG water drops use actual height");
    tall.height = 2000;
    check(!dropPercent(tall) && !request(Kind::Water, waterDrops, tall),
        "PNG without reachable native drops rejected");
    auto border = request(Kind::Border, 0, s);
    check(border && border->command == "!border yes" && matches(*border, s),
        "native inverted border");
    auto style = request(Kind::Style, 1, s);
    check(style && style->command == "!style two islands" && matches(*style, s),
        "native style mapping");
    auto texture = request(Kind::Texture, 6, s);
    check(texture && texture->command == "!texture Cheese" && matches(*texture, s),
        "texture command");
    auto retro = request(Kind::Texture, 1, s);
    check(retro && retro->ack == "Map texture will be Desert (Retro) for the next map loaded.",
        "canonical HB Retro reply casing");
    auto farm = request(Kind::Texture, 2, s);
    check(farm && farm->command == "!texture Farm (Retro)", "canonical retro farm name");
    s.texture = 27;
    check(textureFrame(s) == 27 && textureIndex(28, s) == 28,
        "Level texture list has no extra entry");
    check(!request(Kind::Holes, 18, s), "generated placement unavailable");
    s.texture = 6;
    s.landSeed = 0x80000001u;
    State intrinsic;
    check(!available(Kind::Texture, intrinsic) && available(Kind::Random, intrinsic),
        "intrinsic has no stale custom editor parameters");
    State png = s;
    png.kind = 3;
    png.palette = 98;
    png.texture = 27;
    check(textureFrame(png) == 28 && textureIndex(28, png) == 27,
        "PNG Custom texture list insertion");
    png.variant = 1;
    check(textureFrame(png) == 27, "PNG positive variant keeps native index");
    png.variant = -1;
    png.texture = 26;
    check(textureFrame(png) == 27 && textureIndex(26, png) == -1,
        "PNG special variant has no guessed command");
    check(available(Kind::Style, png) && !matches(*style, png) && !available(Kind::Objects, png) &&
              !available(Kind::Holes, png),
        "PNG samples can generate, but PNG receipt cannot confirm generated style");
    png.palette = 97;
    png.holes = 255;
    auto holes = request(Kind::Holes, 255, png);
    check(holes && matches(*holes, png) && !request(Kind::Holes, 256, png),
        "PNG placement byte range");
    check(densityStep(41, 17, 1, true) == 50 && densityStep(100, 17, 1, true) == 0 &&
              densityStep(100, 17, 1, false) == 100,
        "density native frames and wheel clamp");
    check(MapSave::filename(" test.PNG ", 2) == "test.LEV" &&
              MapSave::filename("test", 3) == "test.PNG",
        "received kind chooses saved extension");
    check(!MapSave::filename("../escape", 2) && !MapSave::filename("CON", 2) &&
              !MapSave::filename("LPT1.png", 3) && !MapSave::filename("", 2),
        "export names cannot escape or target devices");
    check(MapSave::subdirectory("folder\\") && !MapSave::subdirectory("..\\") &&
              !MapSave::subdirectory("folder\\..\\"),
        "export directory stays below SavedLevels");
    auto saved = s;
    std::vector<unsigned char> wire(44);
    const unsigned metadata[]{saved.kind, saved.landSeed, saved.objectSeed, saved.cavern,
        saved.subtype, saved.border, saved.objects, saved.bridges, saved.water, saved.texture, 0};
    for (unsigned i = 0; i < 11; ++i)
        for (unsigned j = 0; j < 4; ++j)
            wire[4 * i + j] = metadata[i] >> (8 * j);
    auto exported = MapSave::received(wire, saved);
    check(exported && exported->size() == 40 &&
              std::equal(exported->begin(), exported->end(), wire.begin() + 4),
        "LEV strips only received transport prefix");
    wire.push_back(18);
    exported = MapSave::received(wire, saved);
    check(exported && exported->size() == 41 && exported->back() == 18,
        "HB optional placement byte preserved");
    wire.back() = 19;
    check(!MapSave::received(wire, saved), "mismatched optional placement count rejected");
    wire.pop_back();
    ++saved.water;
    check(!MapSave::received(wire, saved), "mismatching authoritative metadata cannot export");
    wire.pop_back();
    check(!MapSave::received(wire, s), "truncated received map cannot export");
    // PNG chunk-layout fixture for export/cache checks, not image decoding or CRC validation.
    std::vector<unsigned char> pngFile{3, 0, 0, 0, 137, 80, 78, 71, 13, 10, 26, 10};
    const auto chunk = [&](const char* type, const std::vector<unsigned char>& data) {
        const auto payload = pngFile.size() + 8;
        const unsigned n = data.size();
        for (int j = 3; j >= 0; --j)
            pngFile.push_back(n >> (8 * j));
        pngFile.insert(pngFile.end(), type, type + 4);
        pngFile.insert(pngFile.end(), data.begin(), data.end());
        pngFile.insert(pngFile.end(), 4, 0); // CRC not rewritten by byte-preserving export.
        return payload;
    };
    const auto dimensions = chunk("IHDR", std::vector<unsigned char>(13));
    const auto mapMetadata = chunk("waLV", {1, 2, 3, 4, 5});
    const auto compressedPixels = chunk("IDAT", {5, 6, 7});
    chunk("IEND", {});
    State image;
    image.kind = 3;
    auto pngExport = MapSave::received(pngFile, image);
    check(pngExport && std::equal(pngExport->begin(), pngExport->end(), pngFile.begin() + 4),
        "PNG ancillary map metadata preserved byte for byte");
    const auto originalImage = MapImage::identity(pngFile);
    check(originalImage.has_value(), "complete PNG chunk sequence supplies a cache identity");
    pngFile[mapMetadata] ^= 1;
    check(MapImage::identity(pngFile) == originalImage,
        "metadata-only PNG reply reuses decoded pixels");
    auto receivedImage = pngFile;
    pngFile.resize(pngFile.size() - 12);
    chunk("PLTE", {1, 2, 3});
    chunk("IEND", {});
    check(MapImage::identity(pngFile) != originalImage,
        "changed palette invalidates decoded PNG cache");
    pngFile = receivedImage;
    pngFile.resize(pngFile.size() - 12);
    chunk("tRNS", {0});
    chunk("IEND", {});
    check(MapImage::identity(pngFile) != originalImage,
        "changed transparency invalidates decoded PNG cache");
    pngFile = receivedImage;
    pngFile[dimensions] ^= 1;
    check(MapImage::identity(pngFile) != originalImage,
        "changed PNG dimensions cannot reuse base or placement buffer");
    pngFile = receivedImage;
    pngFile[compressedPixels] ^= 1;
    check(MapImage::identity(pngFile) != originalImage,
        "changed compressed pixels invalidate base image cache");
    pngFile[12] = 0xff;
    check(!MapImage::identity(pngFile), "oversized chunk cannot identify an image");
    pngFile[12] = 0;
    pngFile.pop_back();
    check(!MapSave::received(pngFile, image), "truncated PNG is not exportable");
    check(!MapImage::identity(pngFile), "incomplete PNG cannot reuse decoded pixels");
    if (argc == 2)
    {
        std::ifstream input(argv[1], std::ios::binary);
        const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(input)), {});
        if (bytes.size() >= 44 && MapSave::word(bytes, 0) == 2)
        {
            State actual;
            actual.kind = 2;
            actual.landSeed = MapSave::word(bytes, 4);
            actual.objectSeed = MapSave::word(bytes, 8);
            actual.cavern = MapSave::word(bytes, 12);
            actual.subtype = MapSave::word(bytes, 16);
            actual.border = MapSave::word(bytes, 20);
            actual.objects = MapSave::word(bytes, 24);
            actual.bridges = MapSave::word(bytes, 28);
            actual.water = MapSave::word(bytes, 32);
            actual.texture = MapSave::word(bytes, 36) & 0xffff;
            actual.variant = static_cast<short>(MapSave::word(bytes, 36) >> 16);
            if (bytes.size() > 44)
                actual.holes = bytes[44] | (bytes.size() > 45 ? unsigned(bytes[45]) << 8 : 0);
            const auto result = MapSave::received(bytes, actual);
            check(result && std::equal(result->begin(), result->end(), bytes.begin() + 4),
                "actual HB received map roundtrip");
        }
        else
            check(false, "actual HB fixture is a complete generated map");
    }
    if (failures)
        return 1;
    std::puts("map native units, restrictions, server acknowledgments and map completion passed");
    return 0;
}
