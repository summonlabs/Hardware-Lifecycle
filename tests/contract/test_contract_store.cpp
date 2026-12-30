// Hardware Lifecycle - what opening a store may and may not change.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

#include <chrono>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace world;

HL_TEST(store, ARefusedStoreIsLeftAsItWas) {
  hl_test::TempDir directory("contract_store");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> writer = open(root);
    HL_REQUIRE(writer.has_value());
    Driver driver(writer.value());
    HL_REQUIRE(driver.register_object("node").has_value());
  }
  const std::filesystem::path journal = root / "journal.hlj";
  {
    std::fstream file(journal, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(100);
    file.put('\x5A');
    file.put('\xA5');
    file.seekp(0, std::ios::end);
    file << "bytes that were never published";
  }
  const std::uintmax_t size = std::filesystem::file_size(journal);
  HL_CHECK_ERROR(open(root), ErrorCode::StoreCorrupt);
  HL_CHECK_EQ(static_cast<std::uint64_t>(std::filesystem::file_size(journal)), static_cast<std::uint64_t>(size));
}

HL_TEST(store, OpeningAnExistingStoreCreatesNothing) {
  hl_test::TempDir directory("contract_store");
  OpenOptions options;
  options.root = directory.child("missing");
  options.create_if_missing = false;
  HL_CHECK_ERROR(Runtime::open(options), ErrorCode::StoreUninitialized);
  HL_CHECK(!std::filesystem::exists(options.root));
}

#if defined(_WIN32)
HL_TEST(store, AFileHeldForAMomentIsWaitedFor) {
  hl_test::TempDir directory("contract_store");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> writer = open(root);
    HL_REQUIRE(writer.has_value());
    Driver driver(writer.value());
    HL_REQUIRE(driver.register_object("node").has_value());
  }
  for (const char* name : {"manifest.hlb", "journal.hlj"}) {
    const HANDLE held = CreateFileW((root / name).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    HL_REQUIRE(held != INVALID_HANDLE_VALUE);
    std::thread release([held] {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      CloseHandle(held);
    });
    const Result<Runtime> reader = Runtime::open_read_only(root);
    release.join();
    HL_CHECK_EQ(reader.has_value() ? std::string() : describe(reader.error()), std::string());
  }
}
#endif
