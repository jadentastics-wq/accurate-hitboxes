#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

static void outlineRect(CCDrawNode* draw, CCRect const& r, ccColor4F const& color) {
    CCPoint a = ccp(r.getMinX(), r.getMinY()), b = ccp(r.getMaxX(), r.getMinY());
    CCPoint c = ccp(r.getMaxX(), r.getMaxY()), d = ccp(r.getMinX(), r.getMaxY());
    draw->drawSegment(a, b, .35f, color);
    draw->drawSegment(b, c, .35f, color);
    draw->drawSegment(c, d, .35f, color);
    draw->drawSegment(d, a, .35f, color);
}

static void outlineCircle(CCDrawNode* draw, CCPoint center, float radius, ccColor4F const& color) {
    constexpr int STEPS = 48;
    CCPoint last = center + ccp(radius, 0);
    for (int i = 1; i <= STEPS; i++) {
        float angle = i * 6.2831853f / STEPS;
        CCPoint next = center + ccp(std::cos(angle) * radius, std::sin(angle) * radius);
        draw->drawSegment(last, next, .35f, color);
        last = next;
    }
}

class $modify(HitboxLayer, PlayLayer) {
    struct Fields {
        CCDrawNode* draw = nullptr;
    };

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (!m_objectLayer || !m_player1) return;

        auto& draw = m_fields->draw;
        if (!draw) {
            draw = CCDrawNode::create();
            draw->setBlendFunc({ GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA });
            m_objectLayer->addChild(draw, 1500);
        }
        draw->clear();

        float px = m_player1->getPositionX();
        for (auto object : CCArrayExt<GameObject*>(m_objects)) {
            if (std::abs(object->getPositionX() - px) > 700.f || object->m_isGroupDisabled) continue;

            auto type = object->m_objectType;
            bool hazard = type == GameObjectType::Hazard || type == GameObjectType::AnimatedHazard;
            if (!hazard && type != GameObjectType::Solid) continue;

            ccColor4F color = hazard ? ccc4f(1, 0, 0, 1) : ccc4f(0, .5f, 1, 1);
            if (object->m_objectRadius > 0.f) { // saws
                float scale = std::max(std::abs(object->getScaleX()), std::abs(object->getScaleY()));
                outlineCircle(draw, object->getPosition(), object->m_objectRadius * scale, color);
            } else {
                outlineRect(draw, object->getObjectRect(), color);
            }
        }

        outlineRect(draw, m_player1->getObjectRect(), ccc4f(0, 1, 0, 1));
        if (m_player2 && m_player2->isVisible()) {
            outlineRect(draw, m_player2->getObjectRect(), ccc4f(0, 1, 0, 1));
        }
    }
};
