#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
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

static std::array<CCPoint, 3> spikeShape(GameObject* object) {
    auto size = object->getContentSize();
    auto t = object->nodeToParentTransform();
    bool flip = object->isFlipY();
    float base = flip ? size.height : 0.f;
    float tip = flip ? 0.f : size.height;
    return {
        CCPointApplyAffineTransform(ccp(0, base), t),
        CCPointApplyAffineTransform(ccp(size.width, base), t),
        CCPointApplyAffineTransform(ccp(size.width / 2, tip), t)
    };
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

static void drawShapes(CCDrawNode* draw, CCArray* objects, float px, float range) {
    auto color = ccc4f(1, 0, 0, 1);
    for (auto object : CCArrayExt<GameObject*>(objects)) {
        if (std::abs(object->getPositionX() - px) > range || object->m_isGroupDisabled) continue;

        if (object->m_objectRadius > 0.f && isHazard(object)) {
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

    // also draw the new shapes (red) when Show Hitboxes is on
    void updateDebugDraw() {
        GJBaseGameLayer::updateDebugDraw();
        if (!PlayLayer::get() || !m_player1 || !m_debugDrawNode || !m_debugDrawNode->isVisible()) return;

        drawShapes(m_debugDrawNode, m_objects, m_player1->getPositionX(), 700.f);
    }
};

// keeps the outlines up to date while you edit
class EditorHitboxes : public CCNode {
    LevelEditorLayer* m_editor = nullptr;
    CCDrawNode* m_draw = nullptr;

public:
    static EditorHitboxes* create(LevelEditorLayer* editor) {
        auto node = new EditorHitboxes();
        if (node->init()) {
            node->autorelease();
            node->m_editor = editor;
            node->m_draw = CCDrawNode::create();
            node->m_draw->setBlendFunc({ GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA });
            node->addChild(node->m_draw);
            node->scheduleUpdate();
            return node;
        }
        delete node;
        return nullptr;
    }

    void update(float) override {
        m_draw->clear();
        auto layer = m_editor->m_objectLayer;
        auto screen = CCDirector::get()->getWinSize();
        float x = layer->convertToNodeSpace(ccp(screen.width / 2, screen.height / 2)).x;
        float range = screen.width / std::max(layer->getScale(), .1f);
        drawShapes(m_draw, m_editor->m_objects, x, range);
    }
};

class $modify(LevelEditorLayer) {
    bool init(GJGameLevel* level, bool noUI) {
        if (!LevelEditorLayer::init(level, noUI)) return false;
        if (auto node = EditorHitboxes::create(this)) m_objectLayer->addChild(node, 1500);
        return true;
    }
};
