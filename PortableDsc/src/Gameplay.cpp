#include "Gameplay.h"

namespace Comfy::PortableDsc
{
    bool ImportTarget(const Note& note, GameTarget& out)
    {
        using T = PVCommandLayout::TargetType;
        GameTarget target {};
        target.spawnSeconds = note.targetSeconds;
        target.hitSeconds = note.buttonSeconds;
        switch (note.target.Type)
        {
        case T::Triangle: target.button = ButtonType::Triangle; break;
        case T::Circle: target.button = ButtonType::Circle; break;
        case T::Cross: target.button = ButtonType::Cross; break;
        case T::Square: target.button = ButtonType::Square; break;
        case T::TriangleHold: target.button = ButtonType::Triangle; target.hold = true; break;
        case T::CircleHold: target.button = ButtonType::Circle; target.hold = true; break;
        case T::CrossHold: target.button = ButtonType::Cross; target.hold = true; break;
        case T::SquareHold: target.button = ButtonType::Square; target.hold = true; break;
        case T::SlideL: target.button = ButtonType::SlideL; break;
        case T::SlideR: target.button = ButtonType::SlideR; break;
        case T::SlideChainL: target.button = ButtonType::SlideL; target.chain = true; break;
        case T::SlideChainR: target.button = ButtonType::SlideR; target.chain = true; break;
        case T::TriangleChance: target.button = ButtonType::Triangle; target.chance = true; break;
        case T::CircleChance: target.button = ButtonType::Circle; target.chance = true; break;
        case T::CrossChance: target.button = ButtonType::Cross; target.chance = true; break;
        case T::SquareChance: target.button = ButtonType::Square; target.chance = true; break;
        case T::SlideLChance: target.button = ButtonType::SlideL; target.chance = true; break;
        case T::SlideRChance: target.button = ButtonType::SlideR; target.chance = true; break;
        default: return false;
        }
        target.x = static_cast<float>(note.target.PositionX / 250.0f);
        target.y = static_cast<float>(note.target.PositionY / 250.0f);
        target.angle = static_cast<float>(note.target.Angle / 1000.0f);
        target.frequency = static_cast<float>(note.target.Frequency);
        target.amplitude = static_cast<float>(note.target.Amplitude);
        target.distance = static_cast<float>(note.target.Distance / 250.0f);
        out = target;
        return true;
    }

    Hit EvaluateHit(double remainingSeconds, bool slide, bool matchingType, bool touchForgiving)
    {
        using namespace Studio::Editor;
        const TimeSpan remaining = TimeSpan::FromSeconds(remainingSeconds);
        const TimeSpan coolThreshold = touchForgiving
            ? TimeSpan::FromMilliseconds(slide ? 60.0 : 42.0)
            : (slide ? HitThreshold::CoolSlide : HitThreshold::Cool);
        const TimeSpan fineThreshold = touchForgiving
            ? TimeSpan::FromMilliseconds(slide ? 150.0 : 90.0)
            : (slide ? HitThreshold::FineSlide : HitThreshold::Fine);
        const TimeSpan safeThreshold = touchForgiving
            ? TimeSpan::FromMilliseconds(120.0)
            : HitThreshold::Safe;
        const TimeSpan sadThreshold = touchForgiving
            ? TimeSpan::FromMilliseconds(150.0)
            : HitThreshold::Sad;
        Hit hit { HitEvaluation::Worst, HitPrecision::Late, false };
        if (remaining <= coolThreshold && remaining >= -coolThreshold)
        {
            hit.evaluation = matchingType ? HitEvaluation::Cool : HitEvaluation::WrongCool;
            hit.precision = HitThreshold::EvaluatePrecision(remaining, coolThreshold);
            hit.successful = true;
        }
        else if (remaining <= fineThreshold && remaining >= -fineThreshold)
        {
            hit.evaluation = matchingType ? HitEvaluation::Fine : HitEvaluation::WrongFine;
            hit.precision = HitThreshold::EvaluatePrecision(remaining, fineThreshold);
            hit.successful = true;
        }
        else if (remaining <= safeThreshold && remaining >= -safeThreshold)
        {
            hit.evaluation = matchingType ? HitEvaluation::Safe : HitEvaluation::WrongSafe;
            hit.precision = HitThreshold::EvaluatePrecision(remaining, safeThreshold);
        }
        else if (remaining <= sadThreshold && remaining >= -sadThreshold)
        {
            hit.evaluation = matchingType ? HitEvaluation::Sad : HitEvaluation::WrongSad;
            hit.precision = HitThreshold::EvaluatePrecision(remaining, sadThreshold);
        }
        return hit;
    }
}
