#include <doctest.h>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "ChunkBuilder.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
namespace BinaryPrimitives = Base::BinaryPrimitives;

TEST_SUITE("IffFileTests") {
    TEST_CASE("ReplacesSameLengthChunkWithoutMovingTheResourceMap") {
        const auto simi = B({1, 2, 3, 4});
        const auto resources = B({5, 6, 7, 8, 9});
        auto bytes = ChunkBuilder::File({{"SIMI", 1, simi}, {"TEST", 2, B({10, 11})}, {"rsmp", 0, resources}});
        const auto resourceMapOffset = static_cast<std::uint32_t>(
            IffFile::HeaderSize + IffFile::ChunkHeaderSize + simi.size() + IffFile::ChunkHeaderSize + 2);
        BinaryPrimitives::WriteUInt32BigEndian(std::span(bytes).subspan(60), resourceMapOffset);
        const IffFile original(bytes, "replace-chunk.iff");

        const auto updated = original.WithChunkData(ResourceType::Parse("SIMI"), 1, B({20, 21, 22, 23}));

        CHECK(original.Bytes().Length() == updated.Bytes().Length());
        CHECK(original.Bytes().Slice(0, IffFile::HeaderSize).ToArray() ==
              updated.Bytes().Slice(0, IffFile::HeaderSize).ToArray());
        CHECK(BinaryPrimitives::ReadUInt32BigEndian(updated.Bytes().Span().subspan(60)) == resourceMapOffset);
        CHECK(updated.Find(ResourceType::Parse("SIMI"), 1)->Data().ToArray() == B({20, 21, 22, 23}));
        CHECK(updated.Find(ResourceType::Parse("TEST"), 2)->Data().ToArray() == B({10, 11}));
        CHECK(updated.Find(ResourceType::Rsmp, 0)->Data().ToArray() == resources);
        CHECK(original.Find(ResourceType::Parse("SIMI"), 1)->Data().ToArray() == simi);
    }

    TEST_CASE("RejectsReplacementThatWouldInvalidateResourceOffsets") {
        const IffFile file(ChunkBuilder::File({{"SIMI", 1, B({1, 2, 3})}}), "fixed-size.iff");

        CHECK_THROWS_AS(file.WithChunkData(ResourceType::Parse("SIMI"), 1, B({4, 5})), Base::ArgumentException);
    }

    TEST_CASE("MissingChunkDoesNotProduceAnEditedFile") {
        const IffFile file(ChunkBuilder::File({{"SIMI", 1, B({1})}}), "missing.iff");

        CHECK_THROWS_AS(file.WithChunkData(ResourceType::Parse("NGBH"), 1, B({1})), Base::KeyNotFoundException);
    }

    TEST_CASE("LazyChunksAreFoundAgainAfterTheFileIsRewritten") {
        const TempDirectory temp("sims-iff-lazy-");
        const auto path = (temp.Path / "character.iff").string();
        const Base::Bytes large(20000, 7), filler(100, 1);
        Base::WriteAllBytes(path, ChunkBuilder::File({{"BMP_", 1, large}}));
        const auto file = IffFile::OpenLazyReadOnly(path);

        Base::WriteAllBytes(path, ChunkBuilder::File({{"TEST", 2, filler}, {"BMP_", 1, large}}));

        CHECK(file.Find(ResourceType::Bmp, 1)->Data().ToArray() == large);
        CHECK(file.Bytes().Length() == Base::ReadAllBytes(path).size());
    }
}
