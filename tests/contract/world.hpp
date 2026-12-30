#pragma once

// Hardware Lifecycle - what the contract tests share.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fixture.hpp"
#include "process.hpp"
#include "test_framework.hpp"

namespace world {

using namespace hardware_lifecycle;
using hl_fixture::Driver;

[[nodiscard]] inline Result<Runtime> open(const std::filesystem::path& root) {
  OpenOptions options;
  options.root = root;
  return Runtime::open(options);
}

[[nodiscard]] inline ObjectKey key_of(const char* asset) {
  ObjectKey key;
  key.asset = AssetId::parse(asset).value();
  key.hardware_generation = HardwareGeneration::first();
  return key;
}

/// Registers an object and walks it to a state along the table.
[[nodiscard]] inline bool bring_to(Driver& driver, const char* asset, LifecycleState state) {
  return driver.register_object(asset).has_value() && driver.advance_to(key_of(asset), state).has_value();
}

[[nodiscard]] inline HealthObservationRequest observation(Driver& driver, const ObjectKey& key) {
  const int plan = driver.take_plan();
  HealthObservationRequest request;
  request.provenance =
      driver.provenance_for(plan, AuthorityMask(), EvidenceKind::HealthEvidence, "monitoring/probe");
  request.plan = request.provenance.plan;
  request.attempt = request.provenance.attempt;
  request.key = key;
  request.observation.key = key;
  request.observation.health = HealthStatus::Healthy;
  request.observation.source = "monitoring";
  request.observation.evidence_digest = hl_fixture::digest_of(7);
  return request;
}

/// The link of a retired object to its successor, planned against now.
[[nodiscard]] inline ReplacementRequest replacement(Driver& driver, const Runtime& runtime, const ObjectKey& from,
                                                    const ObjectKey& to) {
  const int plan = driver.take_plan();
  ReplacementRequest request;
  request.provenance = driver.provenance_for_mask(
      plan, authority_bit(AuthorityScope::Replacement),
      evidence_bit(EvidenceKind::ReplacementAuthorization) | evidence_bit(EvidenceKind::SuccessorRecord),
      "itsm/replacement");
  request.plan = request.provenance.plan;
  request.attempt = request.provenance.attempt;
  request.predecessor = from;
  request.successor = to;
  const HardwareObject* object = runtime.registry().find(from);
  request.expected_revision = object->revision;
  request.expected_lifecycle_generation = object->lifecycle_generation;
  request.expected_control_epoch = runtime.registry().control_epoch();
  return request;
}

struct ToolRun {
  int exit_code = -1;
  std::string output;

  [[nodiscard]] bool has(std::string_view text) const { return output.find(text) != std::string::npos; }
};

/// Runs the built command line tool as a process of its own.
[[nodiscard]] inline ToolRun tool(const std::vector<std::string>& arguments) {
  ToolRun run;
  hl_test::ChildProcess child;
  std::string error;
  if (!child.start(hl_test::cli_path().empty() ? std::string(HL_CONTRACT_CLI) : hl_test::cli_path(), arguments,
                   error)) {
    run.output = error;
    return run;
  }
  for (const std::string& line : child.read_lines_until_close()) {
    run.output += line + "\n";
  }
  run.exit_code = child.wait();
  return run;
}

[[nodiscard]] inline std::string evidence(const char* kind, char digit, const char* source) {
  return std::string(kind) + ":" + std::string(64, digit) + ":" + source;
}

}  // namespace world
