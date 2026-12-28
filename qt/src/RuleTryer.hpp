#pragma once
#include <QString>

#include "corrupt/rule.h"

// What the rule editor's Try button does (UX-28): one firing in the running game. The editor doesn't
// know the session, so tests and the app each give it one of these.
class RuleTryer
{
  public:
    virtual ~RuleTryer() = default;
    virtual void tryRule(const corrupt::Rule &rule) = 0; // puts the last try back first
    virtual void endTry() = 0;                           // the editor closed: puts the last try back
    struct News
    {
        QString text;
        bool crashed = false;
    };
    virtual News news() = 0; // what the last try did, and what came of it
};
