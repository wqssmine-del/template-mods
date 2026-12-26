#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include <deque>
#include <vector>

using namespace geode::prelude;

namespace {

struct TrailPoint {
    CCRect rect;
    ccColor4B color;
    float age = 0.f;
};

struct HitboxTrailState {
    bool enabled = false;
    std::deque<TrailPoint> points;
    CCDrawNode* drawNode = nullptr;
    CCPoint lastPlayerPos{0.f, 0.f};
    bool hasLastPos = false;
    float stateFlashTimer = 0.f;
    ccColor4B activeStateColor{255, 0, 0, 220}; // по умолчанию красный
};

HitboxTrailState g_state;

ccColor4B getDefaultRed() {
    return {255, 0, 0, 220};
}

ccColor4B getColorSetting(const char* key, ccColor4B fallback) {
    auto mod = Mod::get();
    if (!mod->hasSetting(key)) {
        return fallback;
    }
    // В Geode v5 цвет из настроек обычно читается как ccColor3B / ccColor4B
    auto c = mod->getSettingValue<ccColor3B>(key);
    return {c.r, c.g, c.b, 220};
}

void clearTrail() {
    g_state.points.clear();
    if (g_state.drawNode) {
        g_state.drawNode->clear();
    }
}

void pushPlayerHitbox(GJBaseGameLayer* layer, PlayerObject* player, ccColor4B overrideColor, bool useOverride) {
    if (!g_state.enabled || !player || !g_state.drawNode) {
        return;
    }

    auto pos = player->getPosition();
    if (g_state.hasLastPos && pos.getDistance(g_state.lastPlayerPos) < 2.f && !useOverride) {
        return;
    }
    g_state.lastPlayerPos = pos;
    g_state.hasLastPos = true;

    // TODO: уточнить метод получения хитбокса игрока в bindings 2.2091 (например getObjectRect() / boundingBox())
    CCRect rect = player->boundingBox();

    ccColor4B color = getColorSetting("color-default", getDefaultRed());
    if (useOverride) {
        color = overrideColor;
    } else if (g_state.stateFlashTimer > 0.f) {
        color = g_state.activeStateColor;
    }

    size_t maxPoints = static_cast<size_t>(std::max(10, Mod::get()->getSettingValue<int64_t>("max-points")));
    g_state.points.push_back(TrailPoint{rect, color, 0.f});
    while (g_state.points.size() > maxPoints) {
        g_state.points.pop_front();
    }

    // Привязываем drawNode к слою игры/редактора, если он ещё не там
    if (layer && g_state.drawNode->getParent() != layer) {
        g_state.drawNode->removeFromParentAndCleanup(false);
        layer->addChild(g_state.drawNode, 9999);
    }
}

void redrawTrail(float dt) {
    if (!g_state.drawNode) {
        return;
    }

    g_state.drawNode->clear();

    if (!g_state.enabled) {
        g_state.points.clear();
        return;
    }

    if (g_state.stateFlashTimer > 0.f) {
        g_state.stateFlashTimer = std::max(0.f, g_state.stateFlashTimer - dt);
    }

    float maxAge = static_cast<float>(Mod::get()->getSettingValue<double>("fade-seconds"));
    maxAge = std::max(0.05f, maxAge);

    for (auto it = g_state.points.begin(); it != g_state.points.end();) {
        it->age += dt;
        if (it->age >= maxAge) {
            it = g_state.points.erase(it);
            continue;
        }

        float alphaFactor = 1.f - (it->age / maxAge);
        ccColor4F fill{
            it->color.r / 255.f,
            it->color.g / 255.f,
            it->color.b / 255.f,
            (it->color.a / 255.f) * alphaFactor * 0.20f
        };
        ccColor4F border{
            it->color.r / 255.f,
            it->color.g / 255.f,
            it->color.b / 255.f,
            (it->color.a / 255.f) * alphaFactor
        };

        CCPoint bl{it->rect.getMinX(), it->rect.getMinY()};
        CCPoint tr{it->rect.getMaxX(), it->rect.getMaxY()};

        g_state.drawNode->drawRect(bl, tr, fill, 1.0f, border);
        ++it;
    }
}

} // namespace

class $modify(TrailEditorUI, EditorUI) {
    struct Fields {
        CCMenuItemToggler* m_toggleBtn = nullptr;
    };

    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) {
            return false;
        }

        // Создаём отдельный CCDrawNode, который можно полностью чистить без артефактов
        if (!g_state.drawNode) {
            g_state.drawNode = CCDrawNode::create();
            g_state.drawNode->retain();
        }
        clearTrail();

        // Кнопка вкл/выкл в меню редактора
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});

        auto sprOff = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
        auto sprOn = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
        if (!sprOff) sprOff = CCSprite::create();
        if (!sprOn) sprOn = CCSprite::create();

        auto toggler = CCMenuItemToggler::create(
            sprOff,
            sprOn,
            this,
            menu_selector(TrailEditorUI::onToggleHitboxTrail)
        );

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        toggler->setPosition({winSize.width - 42.f, winSize.height - 95.f});
        toggler->toggle(g_state.enabled);

        menu->addChild(toggler);
        this->addChild(menu, 100);
        m_fields->m_toggleBtn = toggler;

        // Обновление затухания и перерисовки
        this->schedule(schedule_selector(TrailEditorUI::updateTrailLoop), 0.f);

        return true;
    }

    void onToggleHitboxTrail(CCObject* sender) {
        g_state.enabled = !g_state.enabled;
        if (!g_state.enabled) {
            // Жёсткая очистка, чтобы след не оставался на экране
            clearTrail();
            g_state.hasLastPos = false;
        }
    }

    void updateTrailLoop(float dt) {
        if (!m_editorLayer) {
            return;
        }

        if (g_state.enabled) {
            // Рисуем след только основного игрока (m_player1), без m_player2 и объектов
            if (auto player = m_editorLayer->m_player1) {
                pushPlayerHitbox(m_editorLayer, player, getDefaultRed(), false);
            }
        }
        redrawTrail(dt);
    }
};

class $modify(TrailGameLayer, GJBaseGameLayer) {
    // Телепорт / портал
    void exitStaticLevel() {
        clearTrail();
        GJBaseGameLayer::exitStaticLevel();
    }

    // Респавн / старт попытки
    void resetLevelVariables() {
        clearTrail();
        g_state.hasLastPos = false;
        g_state.activeStateColor = getColorSetting("color-spawn", {0, 255, 140, 220});
        g_state.stateFlashTimer = 0.35f;
        GJBaseGameLayer::resetLevelVariables();
    }

    // TODO: при наличии нужного хука телепорта в bindings 2.2091 выставлять:
    // g_state.activeStateColor = getColorSetting("color-teleport", {0, 200, 255, 220});
    // g_state.stateFlashTimer = 0.35f;

    // TODO: при переходе в полёт/корабль/джетпак выставлять:
    // g_state.activeStateColor = getColorSetting("color-flight", {255, 190, 0, 220});
    // g_state.stateFlashTimer = 0.25f;
};

