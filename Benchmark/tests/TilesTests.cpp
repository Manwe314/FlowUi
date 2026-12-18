#include "Workloads/Tiles.hpp"

#include <array>
#include <cstdio>

namespace {
using namespace FlowUi::detail::render;

#define CHECK(expression)                                                         \
	do {                                                                          \
		if (!(expression)) {                                                      \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                             \
		}                                                                         \
	} while (false)

struct DigestPoint {
	std::uint64_t digest;
	std::uint32_t count;
};

} // namespace

int main() {
	bench::Tiles tiles;
	CHECK(!tiles.enterLevel(1));
	CHECK(tiles.prepare(17));
	CHECK(!tiles.enterLevel(0));
	CHECK(!tiles.enterLevel(4097));
	// Independent little-endian fixture digests, including row boundaries and
	// recovery.
	constexpr DigestPoint points[] = {{0x0d448a8b09dee131ull, 1},	{0xfede42dfefb4e39full, 63},
									  {0x992ed8b5edb1237bull, 64},	{0x298c94d4d8bd5ab2ull, 65},
									  {0x5cf74548fdf45f01ull, 256}, {0xebf86b5cf96d8609ull, 4096},
									  {0x992ed8b5edb1237bull, 64}};
	for (const auto& point : points) {
		CHECK(tiles.enterLevel(point.count));
		CHECK(tiles.expectedDigest() == point.digest);
		CHECK(tiles.actualDigest() == 0);
	}

	CHECK(tiles.enterLevel(2));
	CHECK(!tiles.observe());
	std::array commands{RenderPrimitive{.bounds = {0, 0, 1280, 840}, .colorRgba8 = 0xff201810u},
						RenderPrimitive{.bounds = {64, 36, 16, 10}, .colorRgba8 = 0xff0000f0u},
						RenderPrimitive{.bounds = {82, 36, 16, 10}, .colorRgba8 = 0xffb46360u}};
	std::array clips{ClipInterval{{0, 0, 1280, 840}, 0, 3}};
	CHECK(tiles.verify(commands, clips, 0));
	CHECK(tiles.actualDigest() == 0x63f7a190e23c2535ull);
	CHECK(!tiles.verify(std::span(commands).first(2), clips, 0));
	CHECK(!tiles.verify(commands, clips, 1));
	CHECK(tiles.actualDigest() != tiles.expectedDigest());
	commands[1].colorRgba8 = 0xff0106fau;
	CHECK(tiles.verify(commands, clips, 4202));
	CHECK(tiles.actualDigest() == 0x7022a75ebf8d8f74ull);

	commands[2].bounds.x += 1;
	CHECK(!tiles.verify(commands, clips));
	commands[2].bounds.x -= 1;
	commands[2].colorRgba8 ^= 1;
	CHECK(!tiles.verify(commands, clips));
	commands[2].colorRgba8 ^= 1;
	clips[0].primitiveCount = 2;
	CHECK(!tiles.verify(commands, clips));
	clips[0].primitiveCount = 3;
	clips[0].clip.width = 98;
	CHECK(!tiles.verify(commands, clips));
	tiles.retire();
	CHECK(!tiles.enterLevel(2));
	CHECK(tiles.expectedDigest() == 0);
	CHECK(tiles.prepare(UINT32_MAX));
	CHECK(tiles.enterLevel(4096));
	CHECK(tiles.expectedDigest() == 0xa0f3a648a7771e1full);
	tiles.retire();
	return 0;
}
