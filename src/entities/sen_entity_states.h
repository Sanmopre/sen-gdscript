#pragma once

#include "api/sen_object.h"
#include "entities/entity_reckoner.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>

#include <unordered_map>
#include <vector>

namespace godot_sen
{

/// Where RPR entities are, for every frame: takes the `spatial` of the tracked objects straight from Sen, with the time the
/// host committed it, dead-reckons and smooths them (sen::util) and places their nodes. All of it in C++: one call per
/// frame instead of script code per entity.
///
///   states.track(object, node)        once per entity; `node` (may be null) gets its transform from place()
///   states.begin_frame(now, scale)    once per frame, before the Sen client is polled: the clock of the scene
///   states.advance(now)               the situations at `now`: get_values(), get_flags(), in the order of get_ids()
///   states.place(x, y, z, basis)      the nodes' transforms from the situations (changed with set_shown, if at all)
class SenEntityStates: public godot::RefCounted
{
  GDCLASS(SenEntityStates, godot::RefCounted)

public:
  enum Flag
  {
    FLAG_SPATIAL = 1,  // it has a position
    FLAG_STALE = 2,    // no update for `max_age` seconds while moving: it stands where it was then
  };

  SenEntityStates();
  ~SenEntityStates() override;

  // --- entities
  void track(const godot::Ref<SenObject>& object, godot::Node3D* node);
  void untrack(int64_t id);
  void clear();
  int64_t size() const { return static_cast<int64_t>(entries_.size()); }
  bool has(int64_t id) const { return index_.count(id) != 0; }
  void set_stops(int64_t id, bool stops);
  /// An update given by hand (tests, entities that do not come from Sen): the spatial as GDScript has it, made at `time`.
  bool update_spatial(int64_t id, const godot::Variant& spatial, double time);

  /// The same, as it comes from Sen: committed by the host at `commitTime` (its clock, s), here at `arrivalTime` (the
  /// steady clock, s). For tests of the clock mapping.
  bool update_spatial_timed(int64_t id, const godot::Variant& spatial, double commitTime, double arrivalTime);
  /// An entity without a Sen object behind it (tests, entities made by the scene itself): fed with update_spatial.
  void track_id(int64_t id, godot::Node3D* node);

  // --- every frame
  void begin_frame(double time, double timeScale);
  void advance(double time);
  godot::PackedInt64Array get_ids() const { return ids_; }
  godot::PackedFloat64Array get_values() const { return values_; }
  godot::PackedByteArray get_flags() const { return flags_; }
  void set_shown(int64_t index, double x, double y, double z, double psi, double theta, double phi);
  void place(double originX, double originY, double originZ, const godot::Basis& ecefToEngine);

  // --- one entity
  godot::PackedFloat64Array get_situation(int64_t id, double time);
  godot::Dictionary get_update(int64_t id) const;
  /// The time of the last update (as get_update().time), -1 without one: to ask whether there is a new one without the copy
  double get_update_time(int64_t id) const;
  int64_t get_algorithm(int64_t id) const;
  bool has_spatial(int64_t id) const;

  // --- settings
#define STATE_SETTING(type, name, member)                                                                               \
  void set_##name(type v) { member = v; }                                                                              \
  type get_##name() const { return member; }
  STATE_SETTING(bool, smoothing, config_.smoothing)
  STATE_SETTING(double, max_distance, config_.maxDistance)
  STATE_SETTING(double, max_delta_time, config_.maxDeltaTime)
  STATE_SETTING(double, smoothing_interval, config_.smoothingInterval)
  STATE_SETTING(double, position_convergence_time, config_.positionConvergenceTime)
  STATE_SETTING(double, position_damping, config_.positionDamping)
  STATE_SETTING(double, orientation_convergence_time, config_.orientationConvergenceTime)
  STATE_SETTING(double, orientation_damping, config_.orientationDamping)
  STATE_SETTING(double, unrated_orientation_convergence_time, config_.unratedOrientationConvergenceTime)
  STATE_SETTING(double, unrated_orientation_damping, config_.unratedOrientationDamping)
  STATE_SETTING(double, max_age, maxAge_)
  STATE_SETTING(bool, use_commit_time, useCommitTime_)
#undef STATE_SETTING

  godot::Dictionary get_stats() const;

  // --- internal: from SenClient, on the main thread
  void take(uint32_t objectId, const sen::Var& spatial, int64_t commitNs, int64_t arrivalUs);
  static SenEntityStates* tracking(uint32_t objectId);
  static double seconds(int64_t steadyUs);

protected:
  static void _bind_methods();

private:
  struct Entry
  {
    int64_t id = 0;
    godot::ObjectID node;
    EntityReckoner reckoner;
    // The host's clock against ours: the smallest (arrival - commit) seen, which is the delay of the fastest update
    bool timed = false;
    double base = 0.0;       // seconds
    double baseAt = 0.0;     // arrival of the sample that last set it, seconds
    int late = 0;            // samples in a row far from the base: the host's clock changed
    bool stale = false;
  };

  [[nodiscard]] double madeAt(Entry& e, int64_t commitNs, int64_t arrivalUs);
  [[nodiscard]] double sceneTime(double steadySeconds) const;

  ReckonerConfig config_;
  double maxAge_ = 0.0;
  bool useCommitTime_ = true;
  std::vector<Entry> entries_;
  std::unordered_map<int64_t, size_t> index_;
  godot::PackedInt64Array ids_;
  godot::PackedFloat64Array values_;
  godot::PackedByteArray flags_;
  // The clock of the scene at an instant of the steady clock
  double frameTime_ = 0.0;
  double frameSteady_ = 0.0;
  double timeScale_ = 1.0;
  bool framed_ = false;
  // statistics
  int64_t updates_ = 0;
  int64_t repeats_ = 0;
  double delaySum_ = 0.0;   // above the fastest update, seconds
  double delayMax_ = 0.0;
  int64_t delays_ = 0;
  int64_t staleCount_ = 0;
};

}  // namespace godot_sen
VARIANT_ENUM_CAST(godot_sen::SenEntityStates::Flag);
