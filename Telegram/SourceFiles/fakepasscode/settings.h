#ifndef TELEGRAM_FAKE_PASSCODE_PTG_SETTINGS_H
#define TELEGRAM_FAKE_PASSCODE_PTG_SETTINGS_H
#pragma once

#include <memory>
#include <QtCore/qdatastream.h>

namespace PTG {

    // Dangerous Actions settings
    namespace DASettings {

        // Serialization
        void serialize(QDataStream& out);
        void deserialize(QDataStream& in);

        // Getters/Setters
        bool isChannelJoinCheckEnabled();
        void setChannelJoinCheckEnabled(bool v);
        bool isChatJoinCheckEnabled();
        void setChatJoinCheckEnabled(bool v);
        bool isMakeReactionCheckEnabled();
        void setMakeReactionCheckEnabled(bool v);
        bool isPostCommentCheckEnabled();
        void setPostCommentCheckEnabled(bool v);
        bool isStartBotCheckEnabled();
        void setStartBotCheckEnabled(bool v);
    };

    // Portable settings
    void SetHWLockEnabled(bool v);
    bool IsHWLockEnabled();

    enum SuppressHWLockLogErrorsLevel {
        NO_SUPPRESS_LOGS = 0,
        SUPPRESS_ERRORS_ONLY = 1,
        SUPPRESS_BANNER = 2
    };
    SuppressHWLockLogErrorsLevel SuppressHWLockLogErrors();
    void SetSuppressHWLockLogErrors(SuppressHWLockLogErrorsLevel v);

    bool BlockInteractiveMessages();
    void SetBlockInteractiveMessages(bool value);
    bool InteractiveMessagesBlocked();

    // Settings
    void SetLastVerifyCheck(TimeId);
    TimeId GetLastVerifyCheck();

    void SetLastVerifyMSG_ID(quint64);
    quint64 GetLastVerifyMSG_ID();

    // Persistent PTG settings (non-DA)
    void serialize(QDataStream& out);
    void deserialize(QDataStream& in);

    TimeId GetPrivacyLastReviewTime();
    void SetPrivacyLastReviewTime(TimeId t);
    int GetPrivacyLastReviewInsecureCount();
    void SetPrivacyLastReviewInsecureCount(int n);
    TimeId GetLastSessionCheckTime();
    void SetLastSessionCheckTime(TimeId t);
    bool IsSessionAnomalyPending();
    void SetSessionAnomalyPending(bool v);
}

#endif // TELEGRAM_FAKE_PASSCODE_PTG_SETTINGS_H
