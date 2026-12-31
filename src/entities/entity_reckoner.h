// Dead reckoning of one RPR entity with Sen's own library (sen::util: the algorithms of IEEE 1278.1 Annex E and the
// smoothing between updates), plus what an image generator needs on top of it.
#pragma once

#include "sen/core/meta/var.h"
#include "sen/util/dr/algorithms.h"

namespace godot_sen
{

/// What the reckoner is told to do (sen::util::DrConfig, in seconds, and the additions).
struct ReckonerConfig
{
  bool smoothing = true;
  double maxDistance = 100000.0;
  double maxDeltaTime = 1.0;
  double smoothingInterval = 0.02;
  double positionConvergenceTime = 0.5;
  double positionDamping = 1.0;
  double orientationConvergenceTime = 0.05;
  double orientationDamping = 20.0;
  /// The same for updates that carry no angular velocity (static, FPW, FVW): their orientation only changes at each
  /// update, so it is spread over about the update interval.
  double unratedOrientationConvergenceTime = 0.5;
  double unratedOrientationDamping = 2.0;
};

/// An RPR spatial as plain numbers.
struct SpatialUpdate
{
  sen::util::SpatialAlgorithm algorithm = sen::util::SpatialAlgorithm::drStatic;
  bool frozen = false;
  bool hasRates = false;  // it carries an angular velocity
  double x = 0.0, y = 0.0, z = 0.0;
  float psi = 0.0F, theta = 0.0F, phi = 0.0F;
  float vx = 0.0F, vy = 0.0F, vz = 0.0F;
  float ax = 0.0F, ay = 0.0F, az = 0.0F;
  float wx = 0.0F, wy = 0.0F, wz = 0.0F;

  [[nodiscard]] bool operator==(const SpatialUpdate& o) const noexcept;
  /// A default-constructed spatial (the Earth's centre): objects carry it before their first real update.
  [[nodiscard]] bool isNowhere() const noexcept { return x == 0.0 && y == 0.0 && z == 0.0; }
  [[nodiscard]] bool moves() const noexcept;
};

/// Reads a spatial from the Sen value of BaseEntity.spatial (a variant of the Spatial*Struct). False: not one.
[[nodiscard]] bool readSpatial(const sen::Var& var, SpatialUpdate& out);

class EntityReckoner
{
public:
  /// A braking entity stops when its deceleration has used up its speed, instead of driving backwards until the next
  /// update. For ground vehicles.
  bool stops = false;

  /// Takes an update that the host made at `time` (seconds). False: nothing new (a repeat, or no position).
  bool update(const SpatialUpdate& spatial, double time);

  /// The situation at `time`, smoothed for world-referenced algorithms.
  [[nodiscard]] const sen::util::Situation& situation(double time, const ReckonerConfig& config);

  [[nodiscard]] bool hasSpatial() const noexcept { return hasSpatial_; }
  [[nodiscard]] const SpatialUpdate& last() const noexcept { return last_; }
  [[nodiscard]] double lastTime() const noexcept { return lastTime_; }

private:
  [[nodiscard]] sen::util::Situation extrapolate(double time) const;

  SpatialUpdate last_;
  double lastTime_ = 0.0;
  bool hasSpatial_ = false;
  bool smoothed_ = false;
  sen::util::Situation lastSituation_;
  sen::util::Situation smooth_;
  sen::util::Situation out_;
};

}  // namespace godot_sen
