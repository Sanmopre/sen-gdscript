#include "entities/sen_entity_states.h"

#include "convert/var_convert.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace godot;

namespace godot_sen
{

namespace
{

// Which states take the spatial of an object (main thread only)
std::unordered_map<uint32_t, SenEntityStates*>& registry()
{
  static auto* map = new std::unordered_map<uint32_t, SenEntityStates*>();
  return *map;
}

// The host's clock may drift against ours by this much (s per s): the base follows it upwards
constexpr double kDrift = 0.0002;
// An update this far (s) from the base is not delay: the host's clock was set, stopped or runs at another speed
constexpr double kClockJump = 0.25;

double numberOf(const Dictionary& d, const char* key)
{
  const Variant v = d.get(key, 0.0);
  return v.get_type() == Variant::FLOAT || v.get_type() == Variant::INT ? static_cast<double>(v) : 0.0;
}

bool spatialFromVariant(const Variant& spatial, SpatialUpdate& out)
{
  if (spatial.get_type() != Variant::DICTIONARY)
  {
    return false;
  }
  const Dictionary keyed = spatial;
  const Variant inner = keyed.get("value", Variant());
  if (inner.get_type() != Variant::DICTIONARY)
  {
    return false;
  }
  const Dictionary value = inner;
  const Variant location = value.get("worldLocation", Variant());
  if (location.get_type() != Variant::DICTIONARY)
  {
    return false;
  }
  out = {};
  out.algorithm = static_cast<sen::util::SpatialAlgorithm>(std::clamp<int64_t>(static_cast<int64_t>(numberOf(keyed, "key")), 0, 8));
  out.frozen = static_cast<bool>(value.get("isFrozen", false));
  const Dictionary l = location;
  out.x = numberOf(l, "x");
  out.y = numberOf(l, "y");
  out.z = numberOf(l, "z");
  const Variant o = value.get("orientation", Variant());
  if (o.get_type() == Variant::DICTIONARY)
  {
    const Dictionary d = o;
    out.psi = static_cast<float>(numberOf(d, "psi"));
    out.theta = static_cast<float>(numberOf(d, "theta"));
    out.phi = static_cast<float>(numberOf(d, "phi"));
  }
  const Variant v = value.get("velocityVector", Variant());
  if (v.get_type() == Variant::DICTIONARY)
  {
    const Dictionary d = v;
    out.vx = static_cast<float>(numberOf(d, "xVelocity"));
    out.vy = static_cast<float>(numberOf(d, "yVelocity"));
    out.vz = static_cast<float>(numberOf(d, "zVelocity"));
  }
  const Variant a = value.get("accelerationVector", Variant());
  if (a.get_type() == Variant::DICTIONARY)
  {
    const Dictionary d = a;
    out.ax = static_cast<float>(numberOf(d, "xAcceleration"));
    out.ay = static_cast<float>(numberOf(d, "yAcceleration"));
    out.az = static_cast<float>(numberOf(d, "zAcceleration"));
  }
  const Variant w = value.get("angularVelocity", Variant());
  if (w.get_type() == Variant::DICTIONARY)
  {
    const Dictionary d = w;
    out.hasRates = true;
    out.wx = static_cast<float>(numberOf(d, "xAngularVelocity"));
    out.wy = static_cast<float>(numberOf(d, "yAngularVelocity"));
    out.wz = static_cast<float>(numberOf(d, "zAngularVelocity"));
  }
  return true;
}

}  // namespace

SenEntityStates::SenEntityStates() = default;

SenEntityStates::~SenEntityStates() { clear(); }

SenEntityStates* SenEntityStates::tracking(uint32_t objectId)
{
  auto& map = registry();
  const auto it = map.find(objectId);
  return it == map.end() ? nullptr : it->second;
}

double SenEntityStates::seconds(int64_t steadyUs) { return static_cast<double>(steadyUs) * 1e-6; }

void SenEntityStates::track(const Ref<SenObject>& object, Node3D* node)
{
  if (object.is_null())
  {
    return;
  }
  const int64_t id = object->get_id();
  if (index_.count(id) != 0)
  {
    entries_[index_[id]].node = node != nullptr ? ObjectID(node->get_instance_id()) : ObjectID();
    return;
  }
  Entry e;
  e.id = id;
  e.node = node != nullptr ? ObjectID(node->get_instance_id()) : ObjectID();
  index_[id] = entries_.size();
  entries_.push_back(std::move(e));
  ids_.push_back(id);
  registry()[static_cast<uint32_t>(id)] = this;
  // What the object says now, as made now: nothing tells how old it is
  if (object->has_property("spatial"))
  {
    update_spatial(id, object->get_property("spatial"), sceneTime(seconds(steadyMicros())));
  }
  object->defer_property("spatial");
}

void SenEntityStates::track_id(int64_t id, Node3D* node)
{
  if (index_.count(id) != 0)
  {
    entries_[index_[id]].node = node != nullptr ? ObjectID(node->get_instance_id()) : ObjectID();
    return;
  }
  Entry e;
  e.id = id;
  e.node = node != nullptr ? ObjectID(node->get_instance_id()) : ObjectID();
  index_[id] = entries_.size();
  entries_.push_back(std::move(e));
  ids_.push_back(id);
}

void SenEntityStates::untrack(int64_t id)
{
  const auto it = index_.find(id);
  if (it == index_.end())
  {
    return;
  }
  const size_t at = it->second;
  const size_t last = entries_.size() - 1;
  if (at != last)
  {
    entries_[at] = std::move(entries_[last]);
    index_[entries_[at].id] = at;
    ids_[static_cast<int64_t>(at)] = entries_[at].id;
  }
  entries_.pop_back();
  ids_.resize(static_cast<int64_t>(entries_.size()));
  index_.erase(it);
  auto& map = registry();
  const auto found = map.find(static_cast<uint32_t>(id));
  if (found != map.end() && found->second == this)
  {
    map.erase(found);
  }
}

void SenEntityStates::clear()
{
  auto& map = registry();
  for (const Entry& e: entries_)
  {
    const auto found = map.find(static_cast<uint32_t>(e.id));
    if (found != map.end() && found->second == this)
    {
      map.erase(found);
    }
  }
  entries_.clear();
  index_.clear();
  ids_.resize(0);
}

void SenEntityStates::set_stops(int64_t id, bool stops)
{
  const auto it = index_.find(id);
  if (it != index_.end())
  {
    entries_[it->second].reckoner.stops = stops;
  }
}

bool SenEntityStates::update_spatial(int64_t id, const Variant& spatial, double time)
{
  const auto it = index_.find(id);
  SpatialUpdate update;
  if (it == index_.end() || !spatialFromVariant(spatial, update))
  {
    return false;
  }
  ++updates_;
  if (!entries_[it->second].reckoner.update(update, time))
  {
    ++repeats_;
    return false;
  }
  entries_[it->second].stale = false;
  return true;
}

double SenEntityStates::sceneTime(double steadySeconds) const
{
  if (!framed_)
  {
    return steadySeconds;
  }
  return frameTime_ - (frameSteady_ - steadySeconds) * timeScale_;
}

double SenEntityStates::madeAt(Entry& e, int64_t commitNs, int64_t arrivalUs)
{
  const double arrival = seconds(arrivalUs);
  if (!useCommitTime_ || commitNs <= 0)
  {
    return arrival;
  }
  const double behind = arrival - static_cast<double>(commitNs) * 1e-9;  // delay + the difference of the two clocks
  if (!e.timed)
  {
    e.timed = true;
    e.base = behind;
    e.baseAt = arrival;
    e.late = 0;
    ++delays_;
    return arrival;
  }
  const double base = e.base + (arrival - e.baseAt) * kDrift;
  if (behind <= base)
  {
    if (base - behind > kClockJump)
    {
      e.late = 0;
    }
    e.base = behind;
    e.baseAt = arrival;
    ++delays_;  // the fastest so far: no delay
    return arrival;
  }
  double delay = behind - base;
  if (delay > kClockJump)
  {
    // Not a delay any more: after a few of these the host's clock is taken as it is now
    if (++e.late >= 3)
    {
      e.base = behind;
      e.baseAt = arrival;
      e.late = 0;
    }
    return arrival;
  }
  e.late = 0;
  e.base = base;
  e.baseAt = arrival;
  delaySum_ += delay;
  delayMax_ = std::max(delayMax_, delay);
  ++delays_;
  return arrival - delay;
}

void SenEntityStates::take(uint32_t objectId, const sen::Var& spatial, int64_t commitNs, int64_t arrivalUs)
{
  const auto it = index_.find(static_cast<int64_t>(objectId));
  SpatialUpdate update;
  if (it == index_.end() || !readSpatial(spatial, update))
  {
    return;
  }
  Entry& e = entries_[it->second];
  ++updates_;
  const double made = sceneTime(madeAt(e, commitNs, arrivalUs));
  if (!e.reckoner.update(update, made))
  {
    ++repeats_;
    return;
  }
  e.stale = false;
}

bool SenEntityStates::update_spatial_timed(int64_t id, const Variant& spatial, double commitTime, double arrivalTime)
{
  const auto it = index_.find(id);
  SpatialUpdate update;
  if (it == index_.end() || !spatialFromVariant(spatial, update))
  {
    return false;
  }
  Entry& e = entries_[it->second];
  ++updates_;
  const double made = sceneTime(madeAt(e, static_cast<int64_t>(std::llround(commitTime * 1e9)), static_cast<int64_t>(std::llround(arrivalTime * 1e6))));
  if (!e.reckoner.update(update, made))
  {
    ++repeats_;
    return false;
  }
  e.stale = false;
  return true;
}

void SenEntityStates::begin_frame(double time, double timeScale)
{
  frameTime_ = time;
  frameSteady_ = seconds(steadyMicros());
  timeScale_ = timeScale;
  framed_ = true;
}

void SenEntityStates::advance(double time)
{
  const int64_t n = static_cast<int64_t>(entries_.size());
  values_.resize(n * 6);
  flags_.resize(n);
  double* values = values_.ptrw();
  uint8_t* flags = flags_.ptrw();
  staleCount_ = 0;
  for (int64_t i = 0; i < n; ++i)
  {
    Entry& e = entries_[static_cast<size_t>(i)];
    if (!e.reckoner.hasSpatial())
    {
      flags[i] = 0;
      continue;
    }
    double at = time;
    e.stale = maxAge_ > 0.0 && time - e.reckoner.lastTime() > maxAge_ && e.reckoner.last().moves();
    if (e.stale)
    {
      at = e.reckoner.lastTime() + maxAge_;
      ++staleCount_;
    }
    const sen::util::Situation& s = e.reckoner.situation(at, config_);
    double* v = values + i * 6;
    v[0] = s.worldLocation.x.get();
    v[1] = s.worldLocation.y.get();
    v[2] = s.worldLocation.z.get();
    v[3] = s.orientation.psi.get();
    v[4] = s.orientation.theta.get();
    v[5] = s.orientation.phi.get();
    flags[i] = static_cast<uint8_t>(FLAG_SPATIAL | (e.stale ? FLAG_STALE : 0));
  }
}

void SenEntityStates::set_shown(int64_t index, double x, double y, double z, double psi, double theta, double phi)
{
  if (index < 0 || index * 6 + 5 >= values_.size())
  {
    return;
  }
  double* v = values_.ptrw() + index * 6;
  v[0] = x;
  v[1] = y;
  v[2] = z;
  v[3] = psi;
  v[4] = theta;
  v[5] = phi;
}

void SenEntityStates::place(double originX, double originY, double originZ, const Basis& ecefToEngine)
{
  const int64_t n = std::min<int64_t>(static_cast<int64_t>(entries_.size()), flags_.size());
  const double* values = values_.ptr();
  const uint8_t* flags = flags_.ptr();
  for (int64_t i = 0; i < n; ++i)
  {
    if ((flags[i] & FLAG_SPATIAL) == 0)
    {
      continue;
    }
    const Entry& e = entries_[static_cast<size_t>(i)];
    auto* node = e.node.is_valid() ? Object::cast_to<Node3D>(ObjectDB::get_instance(e.node)) : nullptr;
    if (node == nullptr || !node->is_inside_tree())
    {
      continue;
    }
    const double* v = values + i * 6;
    // Body axes (forward, right, down) in ECEF from the RPR Euler angles: psi about Z, then theta about the new Y, then
    // phi about the new X
    const double cpsi = std::cos(v[3]), spsi = std::sin(v[3]);
    const double cth = std::cos(v[4]), sth = std::sin(v[4]);
    const double cphi = std::cos(v[5]), sphi = std::sin(v[5]);
    const Vector3 forward(cth * cpsi, cth * spsi, -sth);
    const Vector3 right(sphi * sth * cpsi - cphi * spsi, sphi * sth * spsi + cphi * cpsi, sphi * cth);
    const Vector3 down(cphi * sth * cpsi + sphi * spsi, cphi * sth * spsi - sphi * cpsi, cphi * cth);
    // The node's frame: right, up, back
    const Basis basis = (ecefToEngine * Basis(right, -down, -forward)).orthonormalized();
    const Vector3 offset(static_cast<real_t>(v[0] - originX), static_cast<real_t>(v[1] - originY), static_cast<real_t>(v[2] - originZ));
    node->set_global_transform(Transform3D(basis, ecefToEngine.xform(offset)));
    if (!node->is_visible())
    {
      node->set_visible(true);
    }
  }
}

PackedFloat64Array SenEntityStates::get_situation(int64_t id, double time)
{
  PackedFloat64Array out;
  const auto it = index_.find(id);
  if (it == index_.end() || !entries_[it->second].reckoner.hasSpatial())
  {
    return out;
  }
  const sen::util::Situation& s = entries_[it->second].reckoner.situation(time, config_);
  out.resize(6);
  double* v = out.ptrw();
  v[0] = s.worldLocation.x.get();
  v[1] = s.worldLocation.y.get();
  v[2] = s.worldLocation.z.get();
  v[3] = s.orientation.psi.get();
  v[4] = s.orientation.theta.get();
  v[5] = s.orientation.phi.get();
  return out;
}

Dictionary SenEntityStates::get_update(int64_t id) const
{
  Dictionary d;
  const auto it = index_.find(id);
  if (it == index_.end() || !entries_[it->second].reckoner.hasSpatial())
  {
    return d;
  }
  const EntityReckoner& r = entries_[it->second].reckoner;
  const SpatialUpdate& u = r.last();
  d["time"] = r.lastTime();
  d["is_frozen"] = u.frozen;
  d["x"] = u.x;
  d["y"] = u.y;
  d["z"] = u.z;
  d["orientation"] = Vector3(u.psi, u.theta, u.phi);
  d["velocity"] = Vector3(u.vx, u.vy, u.vz);
  d["acceleration"] = Vector3(u.ax, u.ay, u.az);
  d["angular_velocity"] = Vector3(u.wx, u.wy, u.wz);
  return d;
}

double SenEntityStates::get_update_time(int64_t id) const
{
  const auto it = index_.find(id);
  if (it == index_.end() || !entries_[it->second].reckoner.hasSpatial())
  {
    return -1.0;
  }
  return entries_[it->second].reckoner.lastTime();
}

int64_t SenEntityStates::get_algorithm(int64_t id) const
{
  const auto it = index_.find(id);
  return it == index_.end() ? 0 : static_cast<int64_t>(entries_[it->second].reckoner.last().algorithm);
}

bool SenEntityStates::has_spatial(int64_t id) const
{
  const auto it = index_.find(id);
  return it != index_.end() && entries_[it->second].reckoner.hasSpatial();
}

Dictionary SenEntityStates::get_stats() const
{
  Dictionary d;
  d["entities"] = size();
  d["updates"] = updates_;
  d["repeats"] = repeats_;
  d["stale"] = staleCount_;
  d["timed_updates"] = delays_;
  d["mean_delay_ms"] = delays_ > 0 ? delaySum_ / static_cast<double>(delays_) * 1000.0 : 0.0;
  d["max_delay_ms"] = delayMax_ * 1000.0;
  return d;
}

void SenEntityStates::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("track", "object", "node"), &SenEntityStates::track);
  ClassDB::bind_method(D_METHOD("untrack", "id"), &SenEntityStates::untrack);
  ClassDB::bind_method(D_METHOD("clear"), &SenEntityStates::clear);
  ClassDB::bind_method(D_METHOD("size"), &SenEntityStates::size);
  ClassDB::bind_method(D_METHOD("has", "id"), &SenEntityStates::has);
  ClassDB::bind_method(D_METHOD("set_stops", "id", "stops"), &SenEntityStates::set_stops);
  ClassDB::bind_method(D_METHOD("update_spatial", "id", "spatial", "time"), &SenEntityStates::update_spatial);
  ClassDB::bind_method(D_METHOD("update_spatial_timed", "id", "spatial", "commit_time", "arrival_time"), &SenEntityStates::update_spatial_timed);
  ClassDB::bind_method(D_METHOD("track_id", "id", "node"), &SenEntityStates::track_id);
  ClassDB::bind_method(D_METHOD("begin_frame", "time", "time_scale"), &SenEntityStates::begin_frame, DEFVAL(1.0));
  ClassDB::bind_method(D_METHOD("advance", "time"), &SenEntityStates::advance);
  ClassDB::bind_method(D_METHOD("get_ids"), &SenEntityStates::get_ids);
  ClassDB::bind_method(D_METHOD("get_values"), &SenEntityStates::get_values);
  ClassDB::bind_method(D_METHOD("get_flags"), &SenEntityStates::get_flags);
  ClassDB::bind_method(D_METHOD("set_shown", "index", "x", "y", "z", "psi", "theta", "phi"), &SenEntityStates::set_shown);
  ClassDB::bind_method(D_METHOD("place", "origin_x", "origin_y", "origin_z", "ecef_to_engine"), &SenEntityStates::place);
  ClassDB::bind_method(D_METHOD("get_situation", "id", "time"), &SenEntityStates::get_situation);
  ClassDB::bind_method(D_METHOD("get_update", "id"), &SenEntityStates::get_update);
  ClassDB::bind_method(D_METHOD("get_update_time", "id"), &SenEntityStates::get_update_time);
  ClassDB::bind_method(D_METHOD("get_algorithm", "id"), &SenEntityStates::get_algorithm);
  ClassDB::bind_method(D_METHOD("has_spatial", "id"), &SenEntityStates::has_spatial);
  ClassDB::bind_method(D_METHOD("get_stats"), &SenEntityStates::get_stats);

#define BIND_SETTING(type, name)                                                                                        \
  ClassDB::bind_method(D_METHOD("set_" #name, "value"), &SenEntityStates::set_##name);                                 \
  ClassDB::bind_method(D_METHOD("get_" #name), &SenEntityStates::get_##name);                                          \
  ADD_PROPERTY(PropertyInfo(type, #name), "set_" #name, "get_" #name);
  BIND_SETTING(Variant::BOOL, smoothing)
  BIND_SETTING(Variant::FLOAT, max_distance)
  BIND_SETTING(Variant::FLOAT, max_delta_time)
  BIND_SETTING(Variant::FLOAT, smoothing_interval)
  BIND_SETTING(Variant::FLOAT, position_convergence_time)
  BIND_SETTING(Variant::FLOAT, position_damping)
  BIND_SETTING(Variant::FLOAT, orientation_convergence_time)
  BIND_SETTING(Variant::FLOAT, orientation_damping)
  BIND_SETTING(Variant::FLOAT, unrated_orientation_convergence_time)
  BIND_SETTING(Variant::FLOAT, unrated_orientation_damping)
  BIND_SETTING(Variant::FLOAT, max_age)
  BIND_SETTING(Variant::BOOL, use_commit_time)
#undef BIND_SETTING

  BIND_ENUM_CONSTANT(FLAG_SPATIAL);
  BIND_ENUM_CONSTANT(FLAG_STALE);
}

}  // namespace godot_sen
