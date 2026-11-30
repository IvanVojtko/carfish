#include "navbridge.h"

// Map QtLocation RouteManeuver.Direction (0..11) onto the Android Auto
// NavigationType (Car App Library Maneuver.TYPE_*). 0/1 == no turn / straight.
static int navTypeFromDir(int dir)
{
    switch (dir) {
    case 2: case 3: return carfish::NavTurnSlightRight;   // light/bear right
    case 4:         return carfish::NavTurnNormalRight;   // right
    case 5:         return carfish::NavTurnSharpRight;    // hard right
    case 6:         return carfish::NavUTurnRight;        // u-turn right
    case 7:         return carfish::NavUTurnLeft;         // u-turn left
    case 8:         return carfish::NavTurnSharpLeft;     // hard left
    case 9:         return carfish::NavTurnNormalLeft;    // left
    case 10: case 11: return carfish::NavTurnSlightLeft;  // light/bear left
    default:        return carfish::NavStraight;          // straight / none
    }
}

carfish::NavigationUpdate NavBridge::toUpdate() const
{
    carfish::NavigationUpdate u;
    u.active = m_active;
    u.rerouting = m_rerouting;
    u.instruction = m_instruction;
    u.road = m_road;
    u.destination = m_destLabel;
    u.stepMeters = m_stepMeters;
    u.remainingMeters = m_remainingMeters;
    u.remainingSeconds = m_remainingSeconds;
    u.eta = m_eta;
    // The map's upcoming maneuvers: {type, exit, road, text, lanes: [[{shape, hl}]]}.
    for (const QVariant &v : m_upcoming) {
        const QVariantMap m = v.toMap();
        carfish::NavigationUpdate::Step step;
        step.type = m.value(QStringLiteral("type")).toInt();
        step.roundaboutExit = m.value(QStringLiteral("exit")).toInt();
        step.road = m.value(QStringLiteral("road")).toString();
        step.text = m.value(QStringLiteral("text")).toString();
        for (const QVariant &lane : m.value(QStringLiteral("lanes")).toList()) {
            QVector<carfish::NavigationUpdate::LaneDirection> dirs;
            for (const QVariant &dv : lane.toList()) {
                const QVariantMap d = dv.toMap();
                carfish::NavigationUpdate::LaneDirection dir;
                dir.shape = d.value(QStringLiteral("shape")).toInt();
                dir.highlighted = d.value(QStringLiteral("hl")).toBool();
                dirs.append(dir);
            }
            step.lanes.append(dirs);
        }
        u.steps.append(step);
    }
    // Only the QtLocation direction: one step with the instruction as its cue.
    if (u.steps.isEmpty()) {
        carfish::NavigationUpdate::Step step;
        step.type = navTypeFromDir(m_dir);
        step.text = m_instruction;
        u.steps.append(step);
    }
    return u;
}
