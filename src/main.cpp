#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <algorithm>
#include <array>
#include <cmath>

using namespace geode::prelude;

// does the player's square overlap this triangle?
static bool hitsTriangle(CCRect const& r, std::array<CCPoint, 3> const& tri) {
    std::array<CCPoint, 4> box = {
        ccp(r.getMinX(), r.getMinY()), ccp(r.getMaxX(), r.getMinY()),
        ccp(r.getMaxX(), r.getMaxY()), ccp(r.getMinX(), r.getMaxY())
    };
    std::array<CCPoint, 5> axes = { ccp(1, 0), ccp(0, 1) };
    for (int i = 0; i < 3; i++) {
        CCPoint edge = tri[(i + 1) % 3] - tri[i];
        axes[i + 2] = ccp(-edge.y, edge.x);
    }
    for (auto const& axis : axes) {
        float a = 1e9f, b = -1e9f, c = 1e9f, d = -1e9f;
        for (auto const& p : tri) {
            float v = p.x * axis.x + p.y * axis.y;
            a = std::min(a, v); b = std::max(b, v);
        }
        for (auto const& p : box) {
            float v = p.x * axis.x + p.y * axis.y;
            c = std::min(c, v); d = std::max(d, v);
        }
        if (b <= c || d <= a) return false; // there is a gap
    }
    return true;
}

static bool isHazard(GameObject* object) {
    return object->m_objectType == GameObjectType::Hazard ||
        object->m_objectType == GameObjectType::AnimatedHazard;
}

static float sawRadius(GameObject* object) {
    auto size = object->getContentSize();
    float scale = std::max(std::abs(object->getScaleX()), std::abs(object->getScaleY()));
    float width = std::min(size.width, size.height);
    return width * scale * (width >= 60.f ? .5f : .45f); // big saws reach the edge
}

static bool isSpike(GameObject* object) {
    int id = object->m_objectID;
    return id == 8 || id == 39 || id == 103 || id == 392;
}

// 1.0 = as big as the picture, lower = smaller hitbox
constexpr float SPIKE_SIZE = 1.f;  // height
constexpr float SPIKE_WIDTH = 1.f; // higher = fatter

static std::array<CCPoint, 3> spikeShape(GameObject* object) {
    auto size = object->getContentSize();
    float halfW = size.width * std::abs(object->getScaleX()) / 2.f * SPIKE_WIDTH;
    float halfH = size.height * std::abs(object->getScaleY()) / 2.f * SPIKE_SIZE;
    // the game can mark a flip in more than one place
    bool flipped = object->m_isFlipY || object->isFlipY() || object->getScaleY() < 0.f;
    float up = flipped ? -1.f : 1.f; // upside down spikes point down

    float angle = CC_DEGREES_TO_RADIANS(object->getRotation()); // clockwise
    float cs = std::cos(angle), sn = std::sin(angle);
    CCPoint center = object->getPosition();
    auto place = [&](float x, float y) {
        return center + ccp(x * cs + y * sn, -x * sn + y * cs);
    };

    return { place(-halfW, -halfH * up), place(halfW, -halfH * up), place(0.f, halfH * up) };
}

static bool touchesShape(PlayerObject* player, GameObject* object) {
    CCRect r = player->getObjectRect();

    if (object->m_objectRadius > 0.f) { // saws: a circle as big as the picture
        if (!isHazard(object)) return false;
        float radius = sawRadius(object);
        CCPoint c = object->getPosition();
        float dx = c.x - std::clamp(c.x, r.getMinX(), r.getMaxX());
        float dy = c.y - std::clamp(c.y, r.getMinY(), r.getMaxY());
        return dx * dx + dy * dy < radius * radius;
    }

    return isSpike(object) && hitsTriangle(r, spikeShape(object));
}

static bool isOrbOrPortal(GameObject* object) {
    switch (object->m_objectID) {
        // orbs
        case 36: case 84: case 141: case 1022: case 1330: case 1333:
        case 1594: case 1704: case 1751: case 3004: case 3027:
        // gravity, gamemode, mirror, size, dual, teleport and speed portals
        case 10: case 11: case 12: case 13: case 45: case 46: case 47:
        case 99: case 101: case 111: case 200: case 201: case 202: case 203:
        case 286: case 287: case 660: case 745: case 747: case 1331:
        case 1334: case 1933: case 2926:
            return true;
        default:
            return false;
    }
}

// does the player's square touch the oval (a circle for orbs) inside this hitbox?
static bool touchesOval(CCRect const& player, CCRect const& box) {
    CCPoint c = ccp(box.getMidX(), box.getMidY());
    float rx = std::max(box.size.width / 2.f, .1f), ry = std::max(box.size.height / 2.f, .1f);
    float dx = (c.x - std::clamp(c.x, player.getMinX(), player.getMaxX())) / rx;
    float dy = (c.y - std::clamp(c.y, player.getMinY(), player.getMaxY())) / ry;
    return dx * dx + dy * dy <= 1.f;
}

static void drawShapes(CCDrawNode* draw, CCArray* objects, float px, float range) {
    auto color = ccc4f(1, 0, 0, 1);
    for (auto object : CCArrayExt<GameObject*>(objects)) {
        if (std::abs(object->getPositionX() - px) > range || object->m_isGroupDisabled) continue;

        if (isOrbOrPortal(object)) { // cyan ovals
            CCRect box = object->getObjectRect();
            CCPoint center = ccp(box.getMidX(), box.getMidY());
            CCPoint last = center + ccp(box.size.width / 2, 0);
            for (int i = 1; i <= 48; i++) {
                float angle = i * 6.2831853f / 48;
                CCPoint next = center + ccp(std::cos(angle) * box.size.width / 2,
                    std::sin(angle) * box.size.height / 2);
                draw->drawSegment(last, next, .15f, ccc4f(0, 1, 1, 1));
                last = next;
            }
        } else if (object->m_objectRadius > 0.f && isHazard(object)) {
            float radius = sawRadius(object);
            CCPoint center = object->getPosition();
            CCPoint last = center + ccp(radius, 0);
            for (int i = 1; i <= 48; i++) {
                float angle = i * 6.2831853f / 48;
                CCPoint next = center + ccp(std::cos(angle) * radius, std::sin(angle) * radius);
                draw->drawSegment(last, next, .15f, color);
                last = next;
            }
        } else if (isSpike(object)) {
            auto tri = spikeShape(object);
            for (int i = 0; i < 3; i++) {
                draw->drawSegment(tri[i], tri[(i + 1) % 3], .15f, color);
            }
        }
    }
}

class $modify(GJBaseGameLayer) {
    int checkCollisions(PlayerObject* player, float dt, bool ignoreDamage) {
        int result = GJBaseGameLayer::checkCollisions(player, dt, ignoreDamage);
        if (ignoreDamage || !PlayLayer::get() || !player || player->m_isDead) return result;

        float px = player->getPositionX();
        for (auto object : CCArrayExt<GameObject*>(m_objects)) {
            float reach = 200.f + (object->m_objectRadius > 0.f ? sawRadius(object) : 0.f);
            if (std::abs(object->getPositionX() - px) > reach || object->m_isGroupDisabled) continue;
            if (touchesShape(player, object)) {
                this->destroyPlayer(player, object);
                break;
            }
        }
        return result;
    }

    // orbs and portals only work when you touch their round shape
    bool canBeActivatedByPlayer(PlayerObject* player, EffectGameObject* object) {
        if (PlayLayer::get() && player && object && isOrbOrPortal(object) &&
            !touchesOval(player->getObjectRect(), object->getObjectRect())) {
            return false;
        }
        return GJBaseGameLayer::canBeActivatedByPlayer(player, object);
    }

    // also draw the new shapes (red) when Show Hitboxes is on
    void updateDebugDraw() {
        GJBaseGameLayer::updateDebugDraw();
        if (!m_objectLayer || !m_debugDrawNode || !m_debugDrawNode->isVisible()) return;

        // centre on what the camera sees, in levels and in the editor
        auto screen = CCDirector::get()->getWinSize();
        float x = m_objectLayer->convertToNodeSpace(ccp(screen.width / 2, screen.height / 2)).x;
        float range = screen.width / std::max(m_objectLayer->getScale(), .1f);
        drawShapes(m_debugDrawNode, m_objects, x, range);
    }
};
