package com.rdna4boost.api;

public enum DormancyReason {
    ACTIVE("运行中", "ACTIVE"),
    NOT_IN_WORLD("未进入世界", "Menu/Loading"),
    NO_SHADERS("未开光影 (节能休眠)", "No Shaders"),
    FEATURES_OFF("FSR 与帧生成均关闭", "All Features OFF"),
    RUNTIME_MISSING("缺少外部 FFX 运行时包", "FFX Runtime Missing"),
    BACKEND_UNAVAILABLE("AMD 加速后端未就绪", "Backend Unavailable");

    public final String zhLabel;
    public final String enLabel;

    DormancyReason(String zhLabel, String enLabel) {
        this.zhLabel = zhLabel;
        this.enLabel = enLabel;
    }
}
