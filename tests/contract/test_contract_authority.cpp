// Hardware Lifecycle - requests the store must never keep.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

using namespace world;

HL_TEST(authority, AReadyObjectBecomesActive) {
  hl_test::TempDir directory("contract_authority");
  Result<Runtime> runtime = open(directory.child("store"));
  HL_REQUIRE(runtime.has_value());
  Driver driver(runtime.value());
  HL_REQUIRE(bring_to(driver, "node", LifecycleState::Active));
  HL_CHECK(driver.object(key_of("node")).state == LifecycleState::Active);
}

HL_TEST(authority, AKindThatDoesNotExistIsRefused) {
  hl_test::TempDir directory("contract_authority");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> runtime = open(root);
    HL_REQUIRE(runtime.has_value());
    Driver driver(runtime.value());
    HL_CHECK_ERROR(driver.register_object("node", LifecycleState::Ordered, HardwareGeneration::first(), "model-x",
                                          static_cast<HardwareKind>(200)),
                   ErrorCode::MalformedRequest);
  }
  // A record the next open cannot decode would have cost the whole store.
  HL_CHECK(open(root).has_value());
}

HL_TEST(authority, AGateThatDoesNotExistIsRefused) {
  hl_test::TempDir directory("contract_authority");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> runtime = open(root);
    HL_REQUIRE(runtime.has_value());
    Driver driver(runtime.value());
    HL_REQUIRE(driver.register_object("node").has_value());
    HL_CHECK_ERROR(driver.set_gate(key_of("node"), static_cast<EligibilityGate>(7)), ErrorCode::MalformedRequest);
  }
  HL_CHECK(open(root).has_value());
}

HL_TEST(authority, AHealthStatusThatDoesNotExistIsRefused) {
  hl_test::TempDir directory("contract_authority");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> runtime = open(root);
    HL_REQUIRE(runtime.has_value());
    Driver driver(runtime.value());
    HL_REQUIRE(driver.register_object("node").has_value());
    HealthObservationRequest health = observation(driver, key_of("node"));
    health.observation.health = static_cast<HealthStatus>(9);
    HL_CHECK_ERROR(runtime.value().observe_health(health), ErrorCode::MalformedRequest);
    HealthObservationRequest readiness = observation(driver, key_of("node"));
    readiness.observation.readiness = static_cast<ReadinessStatus>(9);
    HL_CHECK_ERROR(runtime.value().observe_health(readiness), ErrorCode::MalformedRequest);
    HealthObservationRequest availability = observation(driver, key_of("node"));
    availability.observation.availability = static_cast<AvailabilityStatus>(9);
    HL_CHECK_ERROR(runtime.value().observe_health(availability), ErrorCode::MalformedRequest);
  }
  HL_CHECK(open(root).has_value());
}

HL_TEST(authority, AReasonThatDoesNotExistIsMalformed) {
  Result<Runtime> runtime = Runtime::open_ephemeral();
  HL_REQUIRE(runtime.has_value());
  Driver driver(runtime.value());
  HL_REQUIRE(driver.register_object("node").has_value());
  const int plan = driver.take_plan();
  TransitionRequest request;
  request.provenance = driver.provenance_for(plan, authority_bit(AuthorityScope::Logistics),
                                             EvidenceKind::DeliveryReceipt, "wms/receipt");
  request.plan = request.provenance.plan;
  request.attempt = request.provenance.attempt;
  request.key = key_of("node");
  request.expected_revision = Revision::first();
  request.expected_lifecycle_generation = LifecycleGeneration::first();
  request.expected_control_epoch = runtime.value().registry().control_epoch();
  request.expected_state = LifecycleState::Ordered;
  request.target_state = LifecycleState::Staged;
  request.reason = static_cast<TransitionReason>(200);
  HL_CHECK_ERROR(runtime.value().apply_transition(request), ErrorCode::MalformedRequest);
}

HL_TEST(authority, TheWallClockIsReadStrictly) {
  HL_CHECK(WallClock::parse("2026-01-01T00:00:00.5Z").has_value());
  HL_CHECK_ERROR(WallClock::parse("2026-01-01T00:00:00.xZ"), ErrorCode::MalformedRequest);
  HL_CHECK_ERROR(WallClock::parse("2026-01-01T00:00:00.x5Z"), ErrorCode::MalformedRequest);
  HL_CHECK_ERROR(WallClock::parse("2026-01-01T00:00:00.\n5Z"), ErrorCode::MalformedRequest);
}
