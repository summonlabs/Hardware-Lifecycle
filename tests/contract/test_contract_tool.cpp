// Hardware Lifecycle - command lines, each one a process of its own.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

using namespace world;

namespace {

/// Builds a store with the library, then closes it for the tool.
template <class Fill>
[[nodiscard]] bool prepare(const std::filesystem::path& root, Fill fill) {
  Result<Runtime> runtime = open(root);
  if (!runtime.has_value()) {
    return false;
  }
  Driver driver(runtime.value());
  return fill(driver);
}

[[nodiscard]] std::uint64_t record_count(const std::filesystem::path& root) {
  const Result<Runtime> reader = Runtime::open_read_only(root);
  return reader.has_value() ? reader.value().recovery().record_count : 0;
}

/// Runs one command line twice. The second run has to print the receipt of the
/// first one and to record nothing.
void run_twice(::hl_test::Context& hl_ctx, const std::filesystem::path& root, std::vector<std::string> arguments) {
  arguments.insert(arguments.begin(), {"--store", root.string()});
  const ToolRun first = tool(arguments);
  HL_CHECK_MSG(first.exit_code == 0, first.output.c_str());
  HL_CHECK(first.has("receipt.idempotent_replay: false"));
  const std::uint64_t records = record_count(root);
  const ToolRun again = tool(arguments);
  HL_CHECK_MSG(again.exit_code == 0, again.output.c_str());
  HL_CHECK(again.has("receipt.idempotent_replay: true"));
  HL_CHECK_EQ(record_count(root), records);
}

const std::string kAttestation = evidence("recovery_attestation", 'a', "ops/attest");

}  // namespace

HL_TEST(tool, AReplacementIsLinked) {
  hl_test::TempDir directory("contract_tool");
  const std::filesystem::path root = directory.child("store");
  HL_REQUIRE(prepare(root, [](Driver& driver) {
    return bring_to(driver, "old", LifecycleState::Retired) && bring_to(driver, "new", LifecycleState::Installed);
  }));
  run_twice(hl_ctx, root,
            {"link-replacement", "--attest", "--predecessor", "old@1", "--successor", "new@1", "--plan", "swap",
             "--attempt", "a1", "--actor", "operator-1", "--actor-kind", "operator", "--authority",
             "replacement,recovery", "--evidence", evidence("replacement_authorization", 'b', "itsm/swap"),
             "--evidence", evidence("successor_record", 'c', "itsm/new"), "--evidence", kAttestation});
  const Result<Runtime> reader = Runtime::open_read_only(root);
  HL_REQUIRE(reader.has_value());
  HL_CHECK_EQ(reader.value().registry().lineage().size(), std::size_t{1});
}

HL_TEST(tool, ARepeatedTransitionReturnsItsReceipt) {
  hl_test::TempDir directory("contract_tool");
  const std::filesystem::path root = directory.child("store");
  HL_REQUIRE(prepare(root, [](Driver& driver) { return driver.register_object("node").has_value(); }));
  const std::vector<std::string> arrive = {
      "transition", "--attest",  "--asset",      "node",     "--hardware-generation", "1",
      "--to",       "Staged",    "--reason",     "delivery_accepted", "--plan",       "arrive",
      "--attempt",  "a1",        "--actor",      "operator-1", "--actor-kind",        "operator",
      "--authority", "logistics,recovery", "--evidence", evidence("delivery_receipt", 'b', "wms/1"),
      "--evidence", kAttestation};
  run_twice(hl_ctx, root, arrive);
  // Other content under the same identity stays a conflict.
  std::vector<std::string> other = arrive;
  other.insert(other.begin(), {"--store", root.string()});
  other.push_back("--location");
  other.push_back("dc/rack/slot");
  const ToolRun conflict = tool(other);
  HL_CHECK_EQ(conflict.exit_code, 2);
}

HL_TEST(tool, ARepeatedGateDecisionReturnsItsReceipt) {
  hl_test::TempDir directory("contract_tool");
  const std::filesystem::path root = directory.child("store");
  HL_REQUIRE(prepare(root, [](Driver& driver) { return bring_to(driver, "node", LifecycleState::Installed); }));
  run_twice(hl_ctx, root,
            {"gate", "--attest", "--asset", "node", "--hardware-generation", "1", "--gate", "open", "--plan", "admit",
             "--attempt", "a1", "--actor", "operator-1", "--actor-kind", "operator", "--authority",
             "service,recovery", "--evidence", evidence("service_record", 'b', "itsm/1"), "--evidence", kAttestation});
}

HL_TEST(tool, AForgottenValueIsAUsageError) {
  hl_test::TempDir directory("contract_tool");
  const std::filesystem::path root = directory.child("store");
  HL_REQUIRE(prepare(root, [](Driver& driver) { return driver.register_object("node").has_value(); }));
  const std::uint64_t records = record_count(root);
  // --read-only must not become the name of the source.
  const ToolRun run = tool({"--store", root.string(), "observe-health", "--asset", "node", "--hardware-generation",
                            "1", "--health", "healthy", "--evidence-digest", std::string(64, 'd'), "--plan", "look",
                            "--attempt", "a1", "--actor", "probe", "--actor-kind", "automation", "--evidence",
                            evidence("health_evidence", 'b', "probe/1"), "--source", "--read-only"});
  HL_CHECK_EQ(run.exit_code, 1);
  HL_CHECK(run.has("--source requires a value"));
  HL_CHECK_EQ(record_count(root), records);
}

HL_TEST(tool, ArgumentsAreUtf8) {
  hl_test::TempDir directory("contract_tool");
  const std::filesystem::path root = directory.child("store");
  HL_REQUIRE(prepare(root, [](Driver& driver) { return driver.register_object("node").has_value(); }));
  const std::string source = "F\xC3\xBChler/\xCE\xA9";
  const ToolRun run = tool({"--store", root.string(), "observe-health", "--asset", "node", "--hardware-generation",
                            "1", "--health", "healthy", "--evidence-digest", std::string(64, 'd'), "--plan", "look",
                            "--attempt", "a1", "--actor", "probe", "--actor-kind", "automation", "--evidence",
                            evidence("health_evidence", 'b', "probe/1"), "--source", source});
  HL_CHECK_MSG(run.exit_code == 0, run.output.c_str());
  const Result<Runtime> reader = Runtime::open_read_only(root);
  HL_REQUIRE(reader.has_value());
  const HealthSnapshot* health = reader.value().registry().health(key_of("node"));
  HL_REQUIRE(health != nullptr);
  HL_CHECK_EQ(health->observation.source, source);
}
