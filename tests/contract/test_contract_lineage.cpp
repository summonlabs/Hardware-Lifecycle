// Hardware Lifecycle - replacement links in a preflight and in a comparison.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

using namespace world;

HL_TEST(lineage, APreflightRefusesWhatTheLinkRefuses) {
  Result<Runtime> runtime = Runtime::open_ephemeral();
  HL_REQUIRE(runtime.has_value());
  Driver driver(runtime.value());
  HL_REQUIRE(bring_to(driver, "first", LifecycleState::Retired));
  HL_REQUIRE(bring_to(driver, "second", LifecycleState::Retired));
  const ReplacementRequest link = replacement(driver, runtime.value(), key_of("first"), key_of("second"));
  HL_CHECK(runtime.value().preflight_replacement(link).has_value());
  HL_REQUIRE(runtime.value().link_replacement(link).has_value());
  // The way back would close a circle.
  const ReplacementRequest back = replacement(driver, runtime.value(), key_of("second"), key_of("first"));
  HL_CHECK_ERROR(runtime.value().preflight_replacement(back), ErrorCode::LineageCycle);
  HL_CHECK_ERROR(runtime.value().link_replacement(back), ErrorCode::LineageCycle);
}

HL_TEST(lineage, AComparisonNamesALinkedObject) {
  Result<Runtime> runtime = Runtime::open_ephemeral();
  HL_REQUIRE(runtime.has_value());
  Driver driver(runtime.value());
  HL_REQUIRE(bring_to(driver, "old", LifecycleState::Retired));
  HL_REQUIRE(bring_to(driver, "new", LifecycleState::Installed));
  HL_REQUIRE(bring_to(driver, "other", LifecycleState::Installed));
  const Snapshot before = runtime.value().snapshot(ExportOptions());
  HL_REQUIRE(runtime.value()
                 .link_replacement(replacement(driver, runtime.value(), key_of("old"), key_of("new")))
                 .has_value());
  const Result<SnapshotDiff> diff = diff_snapshots(before, runtime.value().snapshot(ExportOptions()));
  HL_REQUIRE(diff.has_value());
  HL_CHECK_EQ(diff.value().unchanged, std::size_t{1});
  HL_REQUIRE(diff.value().changes.size() == 2);
  for (const ObjectChange& change : diff.value().changes) {
    HL_CHECK(change.kind == ObjectChangeKind::LineageChanged);
  }
}
