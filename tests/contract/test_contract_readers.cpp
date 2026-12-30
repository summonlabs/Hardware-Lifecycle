// Hardware Lifecycle - readers beside a writer that keeps publishing.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

#include <atomic>
#include <mutex>
#include <thread>

using namespace world;

HL_TEST(readers, AReportDescribesTheRecordsThatAreRead) {
  hl_test::TempDir directory("contract_readers");
  const std::filesystem::path root = directory.child("store");
  Result<Runtime> writer = open(root);
  HL_REQUIRE(writer.has_value());
  Driver driver(writer.value());
  HL_REQUIRE(driver.register_object("node").has_value());
  StoreOptions options;
  options.root = root;
  options.mode = StoreMode::ReadOnly;
  const Result<Store> reader = Store::open(options);
  HL_REQUIRE(reader.has_value());
  // Published between the opening and the reading, as any writer may.
  HL_REQUIRE(driver.advance_to(key_of("node"), LifecycleState::Installed).has_value());
  const Result<std::vector<JournalRecord>> records = reader.value().read_records();
  HL_REQUIRE(records.has_value());
  HL_CHECK_EQ(static_cast<std::uint64_t>(records.value().size()), reader.value().recovery().record_count);
}

HL_TEST(readers, AReaderKeepsTheGenerationItOpened) {
  hl_test::TempDir directory("contract_readers");
  const std::filesystem::path root = directory.child("store");
  Result<Runtime> writer = open(root);
  HL_REQUIRE(writer.has_value());
  Driver driver(writer.value());
  HL_REQUIRE(driver.register_object("node").has_value());
  Result<Runtime> reader = Runtime::open_read_only(root);
  HL_REQUIRE(reader.has_value());
  HL_REQUIRE(driver.advance_to(key_of("node"), LifecycleState::Installed).has_value());
  HL_CHECK(reader.value().verify().has_value());
  const Result<std::string> document = reader.value().export_document(ExportOptions());
  HL_REQUIRE(document.has_value());
  Result<Runtime> target = open(directory.child("target"));
  HL_REQUIRE(target.has_value());
  HL_CHECK(target.value().import_document(document.value(), ImportOptions()).has_value());
  HL_CHECK_EQ(target.value().registry().state_digest().hex(), reader.value().registry().state_digest().hex());
}

HL_TEST(readers, AWriterNeverDisturbsAReader) {
  hl_test::TempDir directory("contract_readers");
  const std::filesystem::path root = directory.child("store");
  Result<Runtime> writer = open(root);
  HL_REQUIRE(writer.has_value());
  Driver driver(writer.value());
  HL_REQUIRE(driver.register_object("node").has_value());
  std::atomic<bool> done{false};
  std::mutex guard;
  std::string refusal;
  std::vector<std::thread> readers;
  for (int index = 0; index < 4; ++index) {
    readers.emplace_back([&root, &done, &guard, &refusal] {
      while (!done.load()) {
        const Result<Runtime> reader = Runtime::open_read_only(root);
        const Result<Digest> verified =
            reader.has_value() ? reader.value().verify() : Result<Digest>(reader.error());
        if (!verified.has_value()) {
          const std::lock_guard<std::mutex> lock(guard);
          refusal = describe(verified.error());
          done.store(true);
        }
      }
    });
  }
  std::string failure;
  for (int commit = 0; commit < 150 && failure.empty() && !done.load(); ++commit) {
    const Result<HealthReceipt> receipt = writer.value().observe_health(observation(driver, key_of("node")));
    if (!receipt.has_value()) {
      failure = describe(receipt.error());
    }
  }
  done.store(true);
  for (std::thread& reader : readers) {
    reader.join();
  }
  HL_CHECK_EQ(refusal, std::string());
  HL_CHECK_EQ(failure, std::string());
}
