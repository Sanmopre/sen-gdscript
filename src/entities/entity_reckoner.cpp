#include "entities/entity_reckoner.h"

#include "sen/util/dr/detail/dead_reckoner_impl.h"

#include <chrono>
#include <cmath>

namespace godot_sen
{

namespace
{

constexpr float kEpsilon = 0.1F;  // m/s, m/s2: below this an entity is not moving (Sen's constants.h)

sen::TimeStamp stamp(double seconds)
{
  return sen::TimeStamp(sen::Duration(std::chrono::nanoseconds(static_cast<int64_t>(std::llround(seconds * 1e9)))));
}

sen::Duration span(double seconds)
{
  return sen::Duration(std::chrono::nanoseconds(static_cast<int64_t>(std::llround(seconds * 1e9))));
}

const sen::Var* field(const sen::VarMap& map, std::string_view name)
{
  const auto it = map.find(name);
  return it == map.end() ? nullptr : &it->second;
}

template <typename T>
T number(const sen::VarMap& map, std::string_view name)
{
  const sen::Var* v = field(map, name);
  return v == nullptr || v->holds<std::monostate>() ? T {} : v->getCopyAs<T>();
}

const sen::VarMap* group(const sen::VarMap& map, std::string_view name)
{
  const sen::Var* v = field(map, name);
  return v != nullptr && v->holds<sen::VarMap>() ? &v->get<sen::VarMap>() : nullptr;
}

}  // namespace

bool SpatialUpdate::operator==(const SpatialUpdate& o) const noexcept
{
  return algorithm == o.algorithm && frozen == o.frozen && hasRates == o.hasRates && x == o.x && y == o.y && z == o.z &&
         psi == o.psi && theta == o.theta && phi == o.phi && vx == o.vx && vy == o.vy && vz == o.vz && ax == o.ax &&
         ay == o.ay && az == o.az && wx == o.wx && wy == o.wy && wz == o.wz;
}

bool SpatialUpdate::moves() const noexcept
{
  return !frozen && algorithm != sen::util::SpatialAlgorithm::drStatic &&
         (vx != 0.0F || vy != 0.0F || vz != 0.0F || ax != 0.0F || ay != 0.0F || az != 0.0F || wx != 0.0F || wy != 0.0F ||
          wz != 0.0F);
}

bool readSpatial(const sen::Var& var, SpatialUpdate& out)
{
  if (!var.holds<sen::KeyedVar>())
  {
    return false;
  }
  const auto& keyed = var.get<sen::KeyedVar>();
  const auto& inner = std::get<1>(keyed);
  if (!inner || !inner->holds<sen::VarMap>())
  {
    return false;
  }
  const auto& value = inner->get<sen::VarMap>();
  const sen::VarMap* location = group(value, "worldLocation");
  if (location == nullptr)
  {
    return false;
  }
  out = {};
  out.algorithm = static_cast<sen::util::SpatialAlgorithm>(std::min<uint32_t>(std::get<0>(keyed), 8U));
  out.frozen = number<bool>(value, "isFrozen");
  out.x = number<double>(*location, "x");
  out.y = number<double>(*location, "y");
  out.z = number<double>(*location, "z");
  if (const auto* o = group(value, "orientation"))
  {
    out.psi = number<float>(*o, "psi");
    out.theta = number<float>(*o, "theta");
    out.phi = number<float>(*o, "phi");
  }
  if (const auto* v = group(value, "velocityVector"))
  {
    out.vx = number<float>(*v, "xVelocity");
    out.vy = number<float>(*v, "yVelocity");
    out.vz = number<float>(*v, "zVelocity");
  }
  if (const auto* a = group(value, "accelerationVector"))
  {
    out.ax = number<float>(*a, "xAcceleration");
    out.ay = number<float>(*a, "yAcceleration");
    out.az = number<float>(*a, "zAcceleration");
  }
  if (const auto* w = group(value, "angularVelocity"))
  {
    out.hasRates = true;
    out.wx = number<float>(*w, "xAngularVelocity");
    out.wy = number<float>(*w, "yAngularVelocity");
    out.wz = number<float>(*w, "zAngularVelocity");
  }
  return true;
}

bool EntityReckoner::update(const SpatialUpdate& spatial, double time)
{
  // A repeat of the last update brings no news: taking it as the state at `time` would pull a moving entity back to
  // where it was (publishers send unchanged values again, e.g. when other attributes change)
  if (spatial.isNowhere() || (hasSpatial_ && spatial == last_))
  {
    return false;
  }
  last_ = spatial;
  lastTime_ = time;
  hasSpatial_ = true;
  lastSituation_ = {};
  lastSituation_.isFrozen = spatial.frozen;
  lastSituation_.timeStamp = stamp(time);
  lastSituation_.worldLocation = {spatial.x, spatial.y, spatial.z};
  lastSituation_.orientation = {spatial.psi, spatial.theta, spatial.phi};
  lastSituation_.velocityVector = {spatial.vx, spatial.vy, spatial.vz};
  lastSituation_.accelerationVector = {spatial.ax, spatial.ay, spatial.az};
  lastSituation_.angularVelocity = {spatial.wx, spatial.wy, spatial.wz};
  return true;
}

sen::util::Situation EntityReckoner::extrapolate(double time) const
{
  using sen::util::SpatialAlgorithm;
  const sen::TimeStamp at = stamp(time);
  switch (last_.algorithm)
  {
    case SpatialAlgorithm::drFPW:
      return sen::util::drFpw(lastSituation_, at);
    case SpatialAlgorithm::drRPW:
      return sen::util::drRpw(lastSituation_, at);
    case SpatialAlgorithm::drRVW:
      return sen::util::drRvw(lastSituation_, at);
    case SpatialAlgorithm::drFVW:
      return sen::util::drFvw(lastSituation_, at);
    case SpatialAlgorithm::drFPB:
      return sen::util::drFpb(lastSituation_, at);
    case SpatialAlgorithm::drRPB:
      return sen::util::drRpb(lastSituation_, at);
    case SpatialAlgorithm::drRVB:
      return sen::util::drRvb(lastSituation_, at);
    case SpatialAlgorithm::drFVB:
      return sen::util::drFvb(lastSituation_, at);
    case SpatialAlgorithm::drStatic:
    default:
    {
      sen::util::Situation s;
      s.isFrozen = lastSituation_.isFrozen;
      s.timeStamp = at;
      s.worldLocation = lastSituation_.worldLocation;
      s.orientation = lastSituation_.orientation;
      return s;
    }
  }
}

const sen::util::Situation& EntityReckoner::situation(double time, const ReckonerConfig& config)
{
  using sen::util::SpatialAlgorithm;
  if (!hasSpatial_)
  {
    out_ = {};
    return out_;
  }
  sen::util::Situation update;
  bool stopped = false;
  if (stops && !last_.frozen)
  {
    const SpatialAlgorithm a = last_.algorithm;
    const bool accelerated = a == SpatialAlgorithm::drRVW || a == SpatialAlgorithm::drFVW || a == SpatialAlgorithm::drRVB ||
                             a == SpatialAlgorithm::drFVB;
    const double speed = std::sqrt(double(last_.vx) * last_.vx + double(last_.vy) * last_.vy + double(last_.vz) * last_.vz);
    const double braking =
      speed > kEpsilon ? -(double(last_.ax) * last_.vx + double(last_.ay) * last_.vy + double(last_.az) * last_.vz) / speed : 0.0;
    if (accelerated && braking > kEpsilon && time - lastTime_ > speed / braking)
    {
      update = extrapolate(lastTime_ + speed / braking);
      update.timeStamp = stamp(time);
      update.velocityVector = {};
      update.accelerationVector = {};
      update.angularVelocity = {};
      stopped = true;
    }
  }
  if (!stopped)
  {
    update = extrapolate(time);
  }
  update.isFrozen = last_.frozen;
  const bool body = static_cast<int>(last_.algorithm) >= static_cast<int>(SpatialAlgorithm::drFPB);
  if (body || !config.smoothing)
  {
    out_ = update;
    return out_;
  }
  sen::util::DrConfig c;
  c.smoothing = true;
  c.maxDistance = config.maxDistance;
  c.maxDeltaTime = span(config.maxDeltaTime);
  c.smoothingInterval = span(config.smoothingInterval);
  c.positionConvergenceTime = span(config.positionConvergenceTime);
  c.positionDamping = config.positionDamping;
  c.orientationConvergenceTime =
    span(last_.hasRates ? config.orientationConvergenceTime : config.unratedOrientationConvergenceTime);
  c.orientationDamping = last_.hasRates ? config.orientationDamping : config.unratedOrientationDamping;
  c.useCommitTimeAsOrigin = false;
  c.algorithm = last_.algorithm;
  // No smoothing when frozen, or over long gaps in time or distance: it jumps to the update
  const double gap = static_cast<double>(update.timeStamp.sinceEpoch().getNanoseconds() - smooth_.timeStamp.sinceEpoch().getNanoseconds()) * 1e-9;
  const double dx = update.worldLocation.x.get() - smooth_.worldLocation.x.get();
  const double dy = update.worldLocation.y.get() - smooth_.worldLocation.y.get();
  const double dz = update.worldLocation.z.get() - smooth_.worldLocation.z.get();
  if (!smoothed_ || update.isFrozen || gap > config.maxDeltaTime || gap < 0.0 ||
      std::sqrt(dx * dx + dy * dy + dz * dz) > config.maxDistance)
  {
    smooth_ = update;
    smoothed_ = true;
  }
  else if (gap > 1e-6)
  {
    sen::util::impl::smoothImpl(smooth_, update, c);
    smooth_.timeStamp = update.timeStamp;
    smooth_.isFrozen = update.isFrozen;
  }
  out_ = smooth_;
  return out_;
}

}  // namespace godot_sen
