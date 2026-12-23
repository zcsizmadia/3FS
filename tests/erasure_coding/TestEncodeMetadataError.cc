#include <cstdint>
#include <gtest/gtest.h>
#include <liberasurecode/erasurecode.h>
#include <optional>
#include <vector>

#include "erasure_coding/ErasureCodeFactory.h"
#include "erasure_coding/IErasureCode.h"
#include "tests/GtestHelpers.h"

namespace {
// Thread-local, so that tests encoding on other threads are unaffected.
thread_local std::optional<uint32_t> failMetadataCall;
thread_local uint32_t metadataCalls = 0;
thread_local uint32_t cleanupCalls = 0;
}  // namespace

// The linker redirects calls to these two functions here (see CMakeLists.txt).
extern "C" {
int __real_liberasurecode_get_fragment_metadata(char *fragment, fragment_metadata_t *metadata);
int __real_liberasurecode_encode_cleanup(int desc, char **encodedData, char **encodedParity);

int __wrap_liberasurecode_get_fragment_metadata(char *fragment, fragment_metadata_t *metadata) {
  if (metadataCalls++ == failMetadataCall) {
    return -EBADHEADER;
  }
  return __real_liberasurecode_get_fragment_metadata(fragment, metadata);
}

int __wrap_liberasurecode_encode_cleanup(int desc, char **encodedData, char **encodedParity) {
  ++cleanupCalls;
  return __real_liberasurecode_encode_cleanup(desc, encodedData, encodedParity);
}
}

namespace hf3fs::tests {
namespace {
using namespace ::hf3fs::erasure_coding;

class TestEncodeMetadataError : public ::testing::Test {
 protected:
  void SetUp() override { reset(std::nullopt); }
  void TearDown() override { reset(std::nullopt); }

  static void reset(std::optional<uint32_t> failCall) {
    failMetadataCall = failCall;
    metadataCalls = 0;
    cleanupCalls = 0;
  }
};

TEST_F(TestEncodeMetadataError, ReturnsErrorAndFreesBuffers) {
  EncodingArgs args;
  args.encodingType = EncodingType::ISA_L_RS_CAUCHY;
  args.dataFragments = 4;
  args.parityFragments = 2;
  args.wordSize = 8;
  auto ec = ErasureCodeFactory::createErasureCode(args);
  ASSERT_NE(ec, nullptr);

  std::vector<uint8_t> data(4096, 0x5a);
  const uint32_t total = args.dataFragments + args.parityFragments;

  // Covers both data and parity fragments.
  for (uint32_t failed = 0; failed < total; failed++) {
    reset(failed);
    auto result = ec->encode(data);
    ASSERT_ERROR(result, StorageClientCode::kErasureCodeError);
    ASSERT_EQ(metadataCalls, failed + 1);
    ASSERT_EQ(cleanupCalls, 1);
  }

  // The instance stays usable, and the returned object is the only owner of the buffers.
  reset(std::nullopt);
  {
    auto result = ec->encode(data);
    ASSERT_OK(result);
    for (uint32_t i = 0; i < total; i++) {
      ASSERT_EQ((*result)->getRef(i).meta.idx, i);
    }
    ASSERT_EQ(cleanupCalls, 0);
  }
  ASSERT_EQ(cleanupCalls, 1);
}

}  // namespace
}  // namespace hf3fs::tests
