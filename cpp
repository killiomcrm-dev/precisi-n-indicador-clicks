#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <vector>
#include <cmath>

using namespace geode::prelude;

struct PrecisionInput {
    float xPos;
    float yPos;
    float releaseXPos;
    bool isHold;
    bool isPlayer2;
    bool judged = false;
};

struct LevelRouteData {
    std::vector<PrecisionInput> recordedClicks;
    std::vector<PrecisionInput> activeGuide;
    CCDrawNode* drawNode = nullptr;
    CCLabelBMFont* feedbackLabel = nullptr;
    float feedbackTimer = 0.0f;
};

class $modify(PrecisionBaseLayer, GJBaseGameLayer) {
    struct Fields {
        LevelRouteData data;
    };

    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);

        if (!Mod::get()->getSettingValue<bool>("enabled")) return;
        if (!m_player1 || button != 1) return; // Solo salto principal

        auto* player = isPlayer1 ? m_player1 : m_player2;
        if (!player) return;

        float currentX = player->getPositionX();
        float currentY = player->getPositionY();
        bool isRecording = Mod::get()->getSettingValue<bool>("record-mode") && m_isPracticeMode;

        // 1. Grabar ruta precisa en modo practica
        if (isRecording) {
            if (down) {
                m_fields->data.recordedClicks.push_back({
                    currentX, currentY, currentX, false, !isPlayer1, false
                });
            } else if (!m_fields->data.recordedClicks.empty()) {
                auto& last = m_fields->data.recordedClicks.back();
                if (last.isPlayer2 == !isPlayer1 && (currentX - last.xPos) > 12.0f) {
                    last.releaseXPos = currentX;
                    last.isHold = true;
                }
            }
        }

        // 2. Evaluar precision en tiempo real (solo al presionar)
        if (down && !m_fields->data.activeGuide.empty()) {
            float bestDiff = 999999.0f;
            PrecisionInput* closest = nullptr;

            for (auto& input : m_fields->data.activeGuide) {
                if (input.judged || input.isPlayer2 != !isPlayer1) continue;
                float diff = currentX - input.xPos;
                if (std::abs(diff) < std::abs(bestDiff) && std::abs(diff) < 85.0f) {
                    bestDiff = diff;
                    closest = &input;
                }
            }

            if (closest) {
                closest->judged = true;
                showTimingFeedback(bestDiff);
            }
        }
    }

    void showTimingFeedback(float diffX) {
        if (!m_fields->data.feedbackLabel) return;

        float tol = static_cast<float>(Mod::get()->getSettingValue<double>("tolerance-units"));
        // 311.58 unidades/seg es la velocidad base 1x de GD (aprox 1.3 unidades por tick de 240Hz)
        float msError = (diffX / 311.58f) * 1000.0f;

        if (std::abs(diffX) <= tol) {
            m_fields->data.feedbackLabel->setString("PERFECTO (0ms)");
            m_fields->data.feedbackLabel->setColor({ 80, 255, 120 });
        } else if (diffX < 0) {
            m_fields->data.feedbackLabel->setString(fmt::format("TEMPRANO ({:.1f}ms)", msError).c_str());
            m_fields->data.feedbackLabel->setColor({ 255, 200, 60 });
        } else {
            m_fields->data.feedbackLabel->setString(fmt::format("TARDE (+{:.1f}ms)", msError).c_str());
            m_fields->data.feedbackLabel->setColor({ 255, 80, 80 });
        }

        m_fields->data.feedbackLabel->setOpacity(255);
        m_fields->data.feedbackTimer = 0.8f;
    }
};

class $modify(PrecisionPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) return false;

        auto* base = static_cast<PrecisionBaseLayer*>(static_cast<GJBaseGameLayer*>(this));
        
        // Nodo de dibujo anclado directamente al mundo del nivel (cero lag de camara)
        auto drawNode = CCDrawNode::create();
        drawNode->setZOrder(1500);
        if (m_objectLayer) {
            m_objectLayer->addChild(drawNode);
        }
        base->m_fields->data.drawNode = drawNode;

        // Etiqueta flotante de precision
        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto label = CCLabelBMFont::create("", "bigFont.fnt");
        label->setPosition({ winSize.width / 2.0f, winSize.height - 45.0f });
        label->setScale(0.45f);
        label->setOpacity(0);
        label->setZOrder(2000);
        this->addChild(label);
        base->m_fields->data.feedbackLabel = label;

        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();

        auto* base = static_cast<PrecisionBaseLayer*>(static_cast<GJBaseGameLayer*>(this));
        auto& data = base->m_fields->data;

        // Si grabaste en practica y vuelves a modo normal (o reinicias), carga la ruta
        if (!m_isPracticeMode && !data.recordedClicks.empty()) {
            data.activeGuide = data.recordedClicks;
        } else if (m_isPracticeMode && m_checkpoints->count() == 0) {
            // Limpiar grabacion solo si reinicias desde 0% en practica
            data.recordedClicks.clear();
        }

        for (auto& input : data.activeGuide) {
            input.judged = false;
        }
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        auto* base = static_cast<PrecisionBaseLayer*>(static_cast<GJBaseGameLayer*>(this));
        auto& data = base->m_fields->data;

        if (data.feedbackLabel && data.feedbackTimer > 0.0f) {
            data.feedbackTimer -= dt;
            if (data.feedbackTimer <= 0.0f) {
                data.feedbackLabel->setOpacity(0);
            }
        }

        if (!data.drawNode) return;
        data.drawNode->clear();

        if (!Mod::get()->getSettingValue<bool>("enabled") || !m_player1) return;

        float playerX = m_player1->getPositionX();
        bool showHolds = Mod::get()->getSettingValue<bool>("show-hold-bars");

        // Dibujar solo los clics visibles en pantalla (-150 a +600 unidades) para mantener 240+ FPS constantes
        const auto& listToDraw = m_isPracticeMode ? data.recordedClicks : data.activeGuide;

        for (const auto& input : listToDraw) {
            if (input.releaseXPos < playerX - 150.0f) continue;
            if (input.xPos > playerX + 600.0f) break;

            ccColor4F color = input.judged
                ? ccColor4F{ 0.3f, 1.0f, 0.4f, 0.85f }
                : (input.isPlayer2 ? ccColor4F{ 0.2f, 0.8f, 1.0f, 0.9f } : ccColor4F{ 1.0f, 0.9f, 0.2f, 0.9f });

            // Linea vertical exacta de clic
            data.drawNode->drawSegment(
                { input.xPos, input.yPos - 28.0f },
                { input.xPos, input.yPos + 28.0f },
                1.5f,
                color
            );

            // Punto central exacto de la hitbox
            data.drawNode->drawDot({ input.xPos, input.yPos }, 3.5f, { 1.0f, 1.0f, 1.0f, 1.0f });

            // Barra de mantener presionado (Hold)
            if (showHolds && input.isHold) {
                data.drawNode->drawSegment(
                    { input.xPos, input.yPos },
                    { input.releaseXPos, input.yPos },
                    2.5f,
                    { color.r, color.g, color.b, 0.45f }
                );
                // Marca de soltar (Release)
                data.drawNode->drawSegment(
                    { input.releaseXPos, input.yPos - 14.0f },
                    { input.releaseXPos, input.yPos + 14.0f },
                    1.2f,
                    { 1.0f, 0.4f, 0.4f, 0.9f }
                );
            }
        }
    }
};
