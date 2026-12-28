#pragma once 

#include <Arduino.h>

class Button {
public: 
    Button(int pin) : _pin(pin) {}

    void begin() {
        pinMode(_pin, INPUT_PULLUP);
    }

    bool pressed() {
        bool reading = digitalRead(_pin);
        if (reading != _lastReading) {
            _lastReading = reading; 
            _lastChange = millis();
        }

        if (millis() - _lastChange > 30 && reading != _stableState) {
            _stableState = reading; 
            return _stableState == LOW;
        }
        return false;
    }

private: 
    int _pin;
    int _lastReading = HIGH;
    bool _stableState = HIGH;
    unsigned long _lastChange = 0; 
};