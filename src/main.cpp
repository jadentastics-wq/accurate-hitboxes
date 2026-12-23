#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/EditorUI.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <unordered_map>
#include <vector>

using namespace geode::prelude;

namespace {
    // Which pixels of one sprite frame are solid.
    struct Mask {
        int width = 0;
        int height = 0;
        float pixelsPerPoint = 1.f;
        std::vector<bool> solid;
        bool usable = false;
    };

    using MaskKey = std::tuple<unsigned int, float, float, float, float>;
    std::map<MaskKey, Mask> s_masks;

    // Draws the frame off screen once and records its alpha channel.
    Mask const* getMask(CCSprite* source, int threshold) {
        if (!source || !source->getTexture()) return nullptr;

        auto rect = source->getTextureRect();
        MaskKey key{
            source->getTexture()->getName(),
            rect.origin.x, rect.origin.y, rect.size.width, rect.size.height
        };
        if (auto it = s_masks.find(key); it != s_masks.end()) {
            return it->second.usable ? &it->second : nullptr;
        }

        auto& mask = s_masks[key];
        auto size = source->getContentSize();
        int w = static_cast<int>(std::ceil(size.width));
        int h = static_cast<int>(std::ceil(size.height));
        if (w <= 0 || h <= 0 || w > 512 || h > 512) return nullptr;

        auto copy = CCSprite::createWithSpriteFrame(source->displayFrame());
        auto target = CCRenderTexture::create(w, h);
        if (!copy || !target) return nullptr;

        copy->setAnchorPoint({0.f, 0.f});
        copy->setPosition({0.f, 0.f});
        copy->setBlendFunc({GL_ONE, GL_ZERO});

        target->beginWithClear(0.f, 0.f, 0.f, 0.f);
        copy->visit();
        target->end();

        auto image = target->newCCImage(true);
        if (!image) return nullptr;

        mask.width = image->getWidth();
        mask.height = image->getHeight();
        mask.pixelsPerPoint = static_cast<float>(mask.width) / w;
        mask.solid.resize(mask.width * mask.height);

        auto data = image->getData();
        for (int i = 0; i < mask.width * mask.height; i++) {
            bool on = data[i * 4 + 3] >= threshold;
            mask.solid[i] = on;
            if (on) mask.usable = true;
        }
        image->release();

        return mask.usable ? &mask : nullptr;
    }

    // Does any solid pixel of this sprite fall inside the player's box?
    bool touches(CCSprite* sprite, Mask const& mask, GameObject* owner, CCRect const& box) {
        auto toLevel = sprite->nodeToParentTransform();
        if (sprite != owner && sprite->getParent() == owner) {
            toLevel = CCAffineTransformConcat(toLevel, owner->nodeToParentTransform());
        }
        auto toLocal = CCAffineTransformInvert(toLevel);

        auto size = sprite->getContentSize();
        auto bounds = CCRectApplyAffineTransform({0.f, 0.f, size.width, size.height}, toLevel);

        float left = std::max(box.getMinX(), bounds.getMinX());
        float right = std::min(box.getMaxX(), bounds.getMaxX());
        float bottom = std::max(box.getMinY(), bounds.getMinY());
        float top = std::min(box.getMaxY(), bounds.getMaxY());
        if (left >= right || bottom >= top) return false;

        constexpr float step = 0.5f;
        for (float y = bottom + step / 2; y < top; y += step) {
            for (float x = left + step / 2; x < right; x += step) {
                auto p = CCPointApplyAffineTransform({x, y}, toLocal);
                if (p.x < 0 || p.y < 0 || p.x >= size.width || p.y >= size.height) continue;

                float lx = sprite->isFlipX() ? size.width - p.x : p.x;
                float ly = sprite->isFlipY() ? size.height - p.y : p.y;

                int px = static_cast<int>(lx * mask.pixelsPerPoint);
                int py = mask.height - 1 - static_cast<int>(ly * mask.pixelsPerPoint);
                if (px < 0 || py < 0 || px >= mask.width || py >= mask.height) continue;

                if (mask.solid[py * mask.width + px]) return true;
            }
        }
        return false;
    }

    struct Hazard {
        Mask const* body = nullptr;
        Mask const* detail = nullptr;
    };
}

class $modify(HitboxPlayLayer, PlayLayer) {
    struct Fields {
        std::unordered_map<GameObject*, Hazard> m_hazards;
        bool m_enabled = false;
        bool m_realHit = false;
        int m_threshold = 128;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        s_masks.clear();
        m_fields->m_enabled = Mod::get()->getSettingValue<bool>("enabled");
        m_fields->m_threshold = static_cast<int>(
            Mod::get()->getSettingValue<int64_t>("alpha-threshold")
        );

        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        // Changed hitboxes must not earn real progress.
        if (m_fields->m_enabled) m_isTestMode = true;
        return true;
    }

    void addObject(GameObject* object) {
        PlayLayer::addObject(object);

        if (!m_fields->m_enabled || !object) return;
        if (object->m_objectType != GameObjectType::Hazard) return;

        Hazard hazard;
        hazard.body = getMask(object, m_fields->m_threshold);
        if (object->m_colorSprite) {
            hazard.detail = getMask(object->m_colorSprite, m_fields->m_threshold);
        }
        // Objects we cannot read keep their normal hitbox.
        if (hazard.body || hazard.detail) m_fields->m_hazards[object] = hazard;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // Ignore the game's own box/circle hit for hazards we check ourselves.
        if (
            m_fields->m_enabled && !m_fields->m_realHit &&
            object && object != m_anticheatSpike &&
            m_fields->m_hazards.contains(object)
        ) return;

        PlayLayer::destroyPlayer(player, object);
    }

    void checkPixels(PlayerObject* player) {
        if (!m_fields->m_enabled || !player || player->m_isDead) return;

        CCRect box = player->getObjectRect();

        for (auto const& [object, hazard] : m_fields->m_hazards) {
            if (object == m_anticheatSpike) continue;

            // Cheap distance test before the pixel test.
            auto size = object->getContentSize();
            float scale = std::max(std::abs(object->getScaleX()), std::abs(object->getScaleY()));
            float reach = std::max(size.width, size.height) * scale + box.size.width;
            auto pos = object->getPosition();
            if (std::abs(pos.x - box.getMidX()) > reach) continue;
            if (std::abs(pos.y - box.getMidY()) > reach) continue;

            if (object->m_isGroupDisabled || object->m_isNoTouch) continue;

            bool hit =
                (hazard.body && touches(object, *hazard.body, object, box)) ||
                (hazard.detail && object->m_colorSprite &&
                    touches(object->m_colorSprite, *hazard.detail, object, box));

            if (hit) {
                m_fields->m_realHit = true;
                this->destroyPlayer(player, object);
                m_fields->m_realHit = false;
                return;
            }
        }
    }
};

class $modify(HitboxGameLayer, GJBaseGameLayer) {
    int checkCollisions(PlayerObject* player, float dt, bool ignoreDamage) {
        int result = GJBaseGameLayer::checkCollisions(player, dt, ignoreDamage);

        auto playLayer = PlayLayer::get();
        if (!ignoreDamage && playLayer && static_cast<GJBaseGameLayer*>(playLayer) == this) {
            static_cast<HitboxPlayLayer*>(playLayer)->checkPixels(player);
        }
        return result;
    }
};

namespace {
    // Fills the solid pixels of a sprite, one short strip at a time.
    void drawMask(CCDrawNode* draw, CCSprite* sprite, Mask const& mask, GameObject* owner) {
        auto toLevel = sprite->nodeToParentTransform();
        if (sprite != owner && sprite->getParent() == owner) {
            toLevel = CCAffineTransformConcat(toLevel, owner->nodeToParentTransform());
        }
        auto size = sprite->getContentSize();
        float ppp = mask.pixelsPerPoint;
        constexpr int step = 2;

        for (int py = 0; py < mask.height; py += step) {
            int start = -1;
            for (int px = 0; px <= mask.width; px++) {
                bool on = px < mask.width && mask.solid[py * mask.width + px];
                if (on && start < 0) start = px;
                if (on || start < 0) continue;

                float x0 = start / ppp;
                float x1 = px / ppp;
                float y0 = (mask.height - std::min(py + step, mask.height)) / ppp;
                float y1 = (mask.height - py) / ppp;
                if (sprite->isFlipX()) { x0 = size.width - x0; x1 = size.width - x1; }
                if (sprite->isFlipY()) { y0 = size.height - y0; y1 = size.height - y1; }

                CCPoint quad[4] = {
                    CCPointApplyAffineTransform({x0, y0}, toLevel),
                    CCPointApplyAffineTransform({x1, y0}, toLevel),
                    CCPointApplyAffineTransform({x1, y1}, toLevel),
                    CCPointApplyAffineTransform({x0, y1}, toLevel)
                };
                draw->drawPolygon(quad, 4, {1.f, 0.f, 0.f, 0.45f}, 0.f, {0.f, 0.f, 0.f, 0.f});
                start = -1;
            }
        }
    }
}

class $modify(HitboxEditorUI, EditorUI) {
    struct Fields {
        CCDrawNode* m_draw = nullptr;
    };

    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;
        if (!Mod::get()->getSettingValue<bool>("enabled")) return true;

        auto draw = CCDrawNode::create();
        editorLayer->m_objectLayer->addChild(draw, 10000);
        m_fields->m_draw = draw;
        this->schedule(schedule_selector(HitboxEditorUI::redrawHitboxes), 0.1f);
        return true;
    }

    void redrawHitboxes(float) {
        auto draw = m_fields->m_draw;
        if (!draw || !m_editorLayer || !m_editorLayer->m_objects) return;
        draw->clear();

        int threshold = static_cast<int>(
            Mod::get()->getSettingValue<int64_t>("alpha-threshold")
        );
        auto screen = CCDirector::get()->getWinSize();
        int drawn = 0;

        for (auto object : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) {
            if (object->m_objectType != GameObjectType::Hazard || !object->getParent()) continue;

            // Only draw what is on screen, to limit lag.
            auto p = object->getParent()->convertToWorldSpace(object->getPosition());
            if (p.x < -50 || p.y < -50 || p.x > screen.width + 50 || p.y > screen.height + 50) continue;

            if (auto body = getMask(object, threshold)) {
                drawMask(draw, object, *body, object);
            }
            if (object->m_colorSprite) {
                if (auto detail = getMask(object->m_colorSprite, threshold)) {
                    drawMask(draw, object->m_colorSprite, *detail, object);
                }
            }
            if (++drawn >= 300) break;
        }
    }
};
