// Hardware Lifecycle - what a document may say, and what an import accepts.
//
// Copyright 2026 Summon Software Labs.
// Licensed under the Apache License, Version 2.0.

#include "world.hpp"

#include <fstream>

#include "serialization.hpp"

using namespace world;

namespace {

[[nodiscard]] Provenance grant(const char* plan) {
  Provenance value;
  value.actor.id = ActorId::parse("operator-1").value();
  value.actor.kind = ActorKind::Operator;
  value.authority = authority_all();
  value.plan = PlanId::parse(plan).value();
  value.attempt = AttemptId::parse("a1").value();
  EvidenceRef reference;
  reference.kind = EvidenceKind::ProcurementRecord;
  reference.digest = hl_fixture::digest_of(3);
  reference.source = "erp/order";
  value.evidence.push_back(reference);
  return value;
}

/// Writes a document record by record, every digest in order, the way another
/// program could. The state is what this library makes of the records.
class Author {
 public:
  void add(detail::RecordPayload payload, std::uint64_t logical_time) {
    const CommitSequence sequence = CommitSequence::from_value(events_.size() + 1);
    const LogicalTime time = LogicalTime::from_value(logical_time);
    ExportedRecord event;
    event.kind = detail::record_kind_of(payload);
    event.sequence = sequence;
    event.logical_time = time;
    event.payload = detail::encode_payload(payload).value();
    events_.push_back(event);
    (void)detail::apply_payload(state_, payload, sequence, time).has_value();
  }

  void register_object(const char* asset, LifecycleState state, EligibilityGate gate, std::uint64_t logical_time) {
    const std::string plan = std::string("register-") + asset;
    detail::ObjectRegisteredRecord record;
    record.object.key = key_of(asset);
    record.object.kind = HardwareKind::Compute;
    record.object.model = ModelId::parse("model-x").value();
    record.object.lifecycle_generation = LifecycleGeneration::first();
    record.object.revision = Revision::first();
    record.object.state = state;
    record.object.eligibility_gate = gate;
    record.object.created_at = LogicalTime::from_value(logical_time);
    record.object.updated_at = record.object.created_at;
    record.provenance = grant(plan.c_str());
    record.provenance.logical_time = record.object.created_at;
    record.request_digest = hl_fixture::digest_of(1);
    seal(record, logical_time);
    HistoryEntry entry = entry_of(record.provenance, record.receipt_digest, record.object.key, logical_time);
    entry.lifecycle_generation = record.object.lifecycle_generation;
    entry.revision_after = record.object.revision;
    entry.from = state;
    entry.to = state;
    entry.reason = TransitionReason::ObjectRegistered;
    record.entry_chain_digest = compute_entry_chain_digest(Digest(), entry);
    add(record, logical_time);
  }

  void move(const char* asset, LifecycleState to, TransitionReason reason, std::uint64_t logical_time) {
    const HardwareObject* object = state_.find(key_of(asset));
    const std::string plan = std::string("move-") + asset;
    detail::TransitionAppliedRecord record;
    record.key = object->key;
    record.from = object->state;
    record.to = to;
    record.reason = reason;
    record.revision_before = object->revision;
    record.revision_after = object->revision.next().value();
    record.lifecycle_generation_before = object->lifecycle_generation;
    record.lifecycle_generation_after = object->lifecycle_generation.next().value();
    record.gate_before = object->eligibility_gate;
    record.gate_after = object->eligibility_gate;
    record.provenance = grant(plan.c_str());
    record.provenance.logical_time = LogicalTime::from_value(logical_time);
    record.request_digest = hl_fixture::digest_of(2);
    seal(record, logical_time);
    HistoryEntry entry = entry_of(record.provenance, record.receipt_digest, record.key, logical_time);
    entry.lifecycle_generation = record.lifecycle_generation_after;
    entry.revision_before = record.revision_before;
    entry.revision_after = record.revision_after;
    entry.from = record.from;
    entry.to = record.to;
    entry.reason = reason;
    record.entry_chain_digest = compute_entry_chain_digest(state_.history(record.key)->chain_head, entry);
    add(record, logical_time);
  }

  [[nodiscard]] std::string document() const {
    const ExportOptions options;
    return to_json(snapshot_of(state_, events_, ControlEpoch::first(), IncarnationId::first(), options), options)
        .value();
  }

 private:
  template <class Record>
  void seal(Record& record, std::uint64_t logical_time) const {
    record.receipt_digest = compute_receipt_digest(
        detail::reconstruct_receipt(detail::RecordPayload(record), CommitSequence::from_value(events_.size() + 1),
                                    LogicalTime::from_value(logical_time)));
  }

  [[nodiscard]] HistoryEntry entry_of(const Provenance& provenance, const Digest& receipt, const ObjectKey& key,
                                      std::uint64_t logical_time) const {
    HistoryEntry entry;
    entry.commit_sequence = CommitSequence::from_value(events_.size() + 1);
    entry.logical_time = LogicalTime::from_value(logical_time);
    entry.key = key;
    entry.provenance = provenance;
    entry.receipt_digest = receipt;
    return entry;
  }

  Registry state_;
  std::vector<ExportedRecord> events_;
};

/// Imports into a new store. The store must be empty after a refusal, and open
/// again in any case.
[[nodiscard]] Result<ImportReport> import_into(::hl_test::Context& hl_ctx, const std::filesystem::path& root,
                                               const std::string& document) {
  Result<ImportReport> report = Error::make(ErrorCode::Internal, "the target store did not open");
  {
    Result<Runtime> target = open(root);
    if (!target.has_value()) {
      return report;
    }
    report = target.value().import_document(document, ImportOptions());
    HL_CHECK(report.has_value() || target.value().registry().object_count() == 0);
  }
  Result<Runtime> again = open(root);
  HL_CHECK(again.has_value());
  if (again.has_value() && !report.has_value()) {
    HL_CHECK_EQ(again.value().registry().object_count(), std::size_t{0});
  }
  return report;
}

/// A store with a linked replacement, a gate decision and an observation.
[[nodiscard]] bool fill(Runtime& runtime) {
  Driver driver(runtime);
  return bring_to(driver, "old", LifecycleState::Retired) && bring_to(driver, "new", LifecycleState::Installed) &&
         runtime.link_replacement(replacement(driver, runtime, key_of("old"), key_of("new"))).has_value() &&
         runtime.observe_health(observation(driver, key_of("new"))).has_value();
}

}  // namespace

HL_TEST(documents, AnImportIsAllOrNothing) {
  hl_test::TempDir directory("contract_documents");
  Author plain;
  plain.register_object("one", LifecycleState::Ordered, EligibilityGate::Unknown, 1);
  plain.register_object("two", LifecycleState::Ordered, EligibilityGate::Unknown, 2);
  HL_CHECK(import_into(hl_ctx, directory.child("plain"), plain.document()).has_value());
  // The second record leaves a gap in the clock, which no commit accepts.
  Author gap;
  gap.register_object("one", LifecycleState::Ordered, EligibilityGate::Unknown, 1);
  gap.register_object("two", LifecycleState::Ordered, EligibilityGate::Unknown, 5);
  HL_CHECK_ERROR(import_into(hl_ctx, directory.child("gap"), gap.document()), ErrorCode::IntegrityFailure);
}

HL_TEST(documents, AnEdgeOutsideTheTableIsRefused) {
  hl_test::TempDir directory("contract_documents");
  Author edge;
  edge.register_object("node", LifecycleState::Ordered, EligibilityGate::Unknown, 1);
  edge.move("node", LifecycleState::Removed, TransitionReason::OrderCancelled, 2);
  HL_CHECK(import_into(hl_ctx, directory.child("legal"), edge.document()).has_value());
  Author illegal;
  illegal.register_object("node", LifecycleState::Ordered, EligibilityGate::Unknown, 1);
  illegal.move("node", LifecycleState::Active, TransitionReason::CommissioningPassed, 2);
  HL_CHECK_ERROR(import_into(hl_ctx, directory.child("illegal"), illegal.document()), ErrorCode::IntegrityFailure);
  Author reason;
  reason.register_object("node", LifecycleState::Ordered, EligibilityGate::Unknown, 1);
  reason.move("node", LifecycleState::Removed, TransitionReason::PhysicallyRemoved, 2);
  HL_CHECK_ERROR(import_into(hl_ctx, directory.child("reason"), reason.document()), ErrorCode::IntegrityFailure);
}

HL_TEST(documents, NothingIsBornWithAnOpenGate) {
  hl_test::TempDir directory("contract_documents");
  Author author;
  author.register_object("node", LifecycleState::Staged, EligibilityGate::Open, 1);
  HL_CHECK_ERROR(import_into(hl_ctx, directory.child("store"), author.document()), ErrorCode::IntegrityFailure);
}

HL_TEST(documents, AnEditedViewIsRefused) {
  hl_test::TempDir directory("contract_documents");
  Result<Runtime> source = open(directory.child("source"));
  HL_REQUIRE(source.has_value());
  HL_REQUIRE(fill(source.value()));
  const ExportOptions options;
  const Snapshot original = source.value().snapshot(options);
  HL_CHECK(import_into(hl_ctx, directory.child("same"), to_json(original, options).value()).has_value());
  std::vector<Snapshot> edited(5, original);
  edited[0].objects.front().model = ModelId::parse("model-y").value();
  edited[1].history.front().provenance.actor.id = ActorId::parse("somebody").value();
  edited[2].lineage.front().provenance.actor.id = ActorId::parse("somebody").value();
  edited[3].plans.front().request_digest = hl_fixture::digest_of(99);
  edited[4].health.front().observation.health = HealthStatus::Failed;
  for (std::size_t index = 0; index < edited.size(); ++index) {
    HL_CHECK_ERROR(import_into(hl_ctx, directory.child("edited-" + std::to_string(index)),
                               to_json(edited[index], options).value()),
                   ErrorCode::IntegrityFailure);
  }
}

HL_TEST(documents, AViewMayBeLeftOut) {
  hl_test::TempDir directory("contract_documents");
  Result<Runtime> source = open(directory.child("source"));
  HL_REQUIRE(source.has_value());
  HL_REQUIRE(fill(source.value()));
  ExportOptions options;
  options.include_history = false;
  options.include_lineage = false;
  options.include_plans = false;
  options.include_health = false;
  const Result<std::string> document = source.value().export_document(options);
  HL_REQUIRE(document.has_value());
  HL_CHECK(document.value().find("\"importable\": true") != std::string::npos);
  const Result<ImportReport> report = import_into(hl_ctx, directory.child("target"), document.value());
  HL_REQUIRE(report.has_value());
  HL_CHECK_EQ(report.value().produced_state_digest.hex(), source.value().registry().state_digest().hex());
}

HL_TEST(documents, ALogThatCannotBeReadIsNotExported) {
  hl_test::TempDir directory("contract_documents");
  const std::filesystem::path root = directory.child("store");
  {
    Result<Runtime> writer = open(root);
    HL_REQUIRE(writer.has_value());
    HL_REQUIRE(fill(writer.value()));
  }
  Result<Runtime> reader = Runtime::open_read_only(root);
  HL_REQUIRE(reader.has_value());
  HL_CHECK(reader.value().export_document(ExportOptions()).has_value());
  {
    std::fstream journal(root / "journal.hlj", std::ios::binary | std::ios::in | std::ios::out);
    journal.seekp(200);
    journal.put('\x5A');
    journal.put('\xA5');
  }
  HL_CHECK_ERROR(reader.value().export_document(ExportOptions()), ErrorCode::StoreCorrupt);
}
