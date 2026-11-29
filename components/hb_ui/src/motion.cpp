#include "ui/motion.h"

#include <cmath>
#include <cstdio>

#include "ui/theme.h"

// 实现说明：弹簧用"二阶系统的单位阶跃响应"解析解，输入是归一化时间 u∈[0,1]，
// 输出是 0..1 的进度（允许小幅超调）。不需要每帧积分，因此设备端开销只有一次 exp/sin。

namespace hb::ui {
namespace {

constexpr float kOvershootLimit = 1.12f;  // 最大超调 12%，再多就显得"廉价"
constexpr float kUndershootLimit = -0.10f;

float springResponse(float u, float zeta, float omega) {
    if (u <= 0.0f) {
        return 0.0f;
    }
    if (u >= 1.0f) {
        return 1.0f;
    }
    if (zeta >= 0.999f) {  // 临界阻尼：不回弹
        const float t = omega * u;
        return 1.0f - std::exp(-t) * (1.0f + t);
    }
    const float wd = std::sqrt(1.0f - zeta * zeta);
    const float t = omega * u;
    const float value =
        1.0f - std::exp(-zeta * t) * (std::cos(wd * t) + (zeta / wd) * std::sin(wd * t));
    if (value > kOvershootLimit) {
        return kOvershootLimit;
    }
    if (value < kUndershootLimit) {
        return kUndershootLimit;
    }
    return value;
}

int32_t pathWith(const lv_anim_t* a, float zeta, float omega) {
    if (a == nullptr || a->duration == 0) {
        return 1024;
    }
    const float u = static_cast<float>(a->act_time) / static_cast<float>(a->duration);
    const float value = springResponse(u, zeta, omega);
    return static_cast<int32_t>(value * 1024.0f);
}

int32_t softPath(const lv_anim_t* a) { return pathWith(a, 1.0f, 6.0f); }
int32_t snappyPath(const lv_anim_t* a) { return pathWith(a, 0.75f, 7.0f); }
int32_t popPath(const lv_anim_t* a) { return pathWith(a, 0.5f, 8.0f); }

void setOpaExec(void* var, int32_t value) {
    auto* obj = static_cast<lv_obj_t*>(var);
    if (value < 0) {
        value = 0;
    }
    if (value > 255) {
        value = 255;
    }
    lv_obj_set_style_opa(obj, static_cast<lv_opa_t>(value), 0);
}

struct CountCtx {
    lv_obj_t* label;
    const char* fmt;
};

void countExec(void* var, int32_t value) {
    auto* ctx = static_cast<CountCtx*>(var);
    if (ctx == nullptr || ctx->label == nullptr) {
        return;
    }
    char buffer[32];
    bool hasFormat = false;
    for (const char* p = ctx->fmt; p != nullptr && *p != '\0'; ++p) {
        if (*p == '%') {
            hasFormat = true;
            break;
        }
    }
    if (hasFormat) {
        std::snprintf(buffer, sizeof(buffer), ctx->fmt, static_cast<int>(value));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(value));
    }
    lv_label_set_text(ctx->label, buffer);
}

void freeCountCtx(lv_anim_t* a) {
    if (a != nullptr && a->var != nullptr) {
        delete static_cast<CountCtx*>(a->var);
        a->var = nullptr;
    }
}

struct SizeCtx {
    int centerX;
    int centerY;
    int width;
    int height;
};

void sizeExec(void* var, int32_t value) {
    auto* obj = static_cast<lv_obj_t*>(var);
    if (obj == nullptr) {
        return;
    }
    auto* ctx = static_cast<SizeCtx*>(lv_obj_get_user_data(obj));
    if (ctx == nullptr) {
        return;
    }
    const int w = ctx->width * value / 100;
    const int h = ctx->height * value / 100;
    lv_obj_set_size(obj, w, h);
    lv_obj_set_pos(obj, ctx->centerX - w / 2, ctx->centerY - h / 2);
}

}  // namespace

PathCb pathFor(Spring kind) {
    switch (kind) {
        case Spring::Snappy:
            return &snappyPath;
        case Spring::Pop:
            return &popPath;
        case Spring::Soft:
        default:
            return &softPath;
    }
}

void applySpring(lv_anim_t* a, Spring kind) {
    if (a == nullptr) {
        return;
    }
    lv_anim_set_path_cb(a, pathFor(kind));
}

void slideIn(lv_obj_t* obj, int fromX, uint32_t ms, Spring kind) {
    if (obj == nullptr) {
        return;
    }
    lv_anim_t move;
    lv_anim_init(&move);
    lv_anim_set_var(&move, obj);
    lv_anim_set_values(&move, fromX, 0);
    lv_anim_set_duration(&move, ms);
    lv_anim_set_exec_cb(&move, reinterpret_cast<lv_anim_exec_xcb_t>(lv_obj_set_x));
    applySpring(&move, kind);
    lv_anim_start(&move);

    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, obj);
    lv_anim_set_values(&fade, 0, 255);
    lv_anim_set_duration(&fade, ms > 40 ? ms - 40 : ms);
    lv_anim_set_exec_cb(&fade, &setOpaExec);
    applySpring(&fade, Spring::Soft);
    lv_anim_start(&fade);
}

void popIn(lv_obj_t* obj, int centerX, int centerY, int width, int height, uint32_t ms,
           Spring kind) {
    if (obj == nullptr) {
        return;
    }
    auto* ctx = new SizeCtx{centerX, centerY, width, height};
    lv_obj_set_user_data(obj, ctx);
    lv_obj_set_size(obj, width * 92 / 100, height * 92 / 100);
    lv_obj_set_pos(obj, centerX - width * 92 / 200, centerY - height * 92 / 200);

    lv_anim_t grow;
    lv_anim_init(&grow);
    lv_anim_set_var(&grow, obj);
    lv_anim_set_values(&grow, 92, 100);
    lv_anim_set_duration(&grow, ms);
    lv_anim_set_exec_cb(&grow, &sizeExec);
    applySpring(&grow, kind);
    lv_anim_start(&grow);

    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, obj);
    lv_anim_set_values(&fade, 0, 255);
    lv_anim_set_duration(&fade, ms);
    lv_anim_set_exec_cb(&fade, &setOpaExec);
    applySpring(&fade, Spring::Soft);
    lv_anim_start(&fade);
}

void popOut(lv_obj_t* obj, int centerX, int centerY, int width, int height, uint32_t ms,
            Spring kind, void (*onDone)(lv_anim_t*)) {
    if (obj == nullptr) {
        if (onDone != nullptr) {
            onDone(nullptr);
        }
        return;
    }
    lv_obj_set_user_data(obj, new SizeCtx{centerX, centerY, width, height});
    lv_anim_t shrink;
    lv_anim_init(&shrink);
    lv_anim_set_var(&shrink, obj);
    lv_anim_set_values(&shrink, 100, 94);
    lv_anim_set_duration(&shrink, ms);
    lv_anim_set_exec_cb(&shrink, &sizeExec);
    applySpring(&shrink, kind);
    if (onDone != nullptr) {
        lv_anim_set_ready_cb(&shrink, onDone);
    }
    lv_anim_start(&shrink);

    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, obj);
    lv_anim_set_values(&fade, 255, 0);
    lv_anim_set_duration(&fade, ms);
    lv_anim_set_exec_cb(&fade, &setOpaExec);
    applySpring(&fade, Spring::Soft);
    lv_anim_start(&fade);
}

void countUp(lv_obj_t* label, const char* fmt, int from, int to, uint32_t ms, Spring kind) {
    if (label == nullptr) {
        return;
    }
    auto* ctx = new CountCtx{label, fmt};
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, ctx);
    lv_anim_set_values(&anim, from, to);
    lv_anim_set_duration(&anim, ms);
    lv_anim_set_exec_cb(&anim, &countExec);
    applySpring(&anim, kind);
    lv_anim_set_ready_cb(&anim, &freeCountCtx);
    lv_anim_start(&anim);
}

void springToX(lv_obj_t* obj, int targetX, uint32_t ms, Spring kind) {
    if (obj == nullptr) {
        return;
    }
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_values(&anim, lv_obj_get_x(obj), targetX);
    lv_anim_set_duration(&anim, ms);
    lv_anim_set_exec_cb(&anim, reinterpret_cast<lv_anim_exec_xcb_t>(lv_obj_set_x));
    applySpring(&anim, kind);
    lv_anim_start(&anim);
}

}  // namespace hb::ui
