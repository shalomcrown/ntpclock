#pragma once

#include "ClockFormat.h"
#include "HeadlessConfig.h"

#include <QImage>
#include <QObject>

#include <functional>

class ClockWidget;

//================================================================================
// Draws the clock into frames with no window, no camera, and no permission
// screen. The time on a frame is read when the frame is painted, so it is
// accurate to the few milliseconds the paint itself takes.
class HeadlessSource : public QObject {
    Q_OBJECT

public:
//================================================================================
    HeadlessSource(const HeadlessConfig& config, std::function<ClockSnapshot()> source, QObject* parent = nullptr);

//================================================================================
    ~HeadlessSource() override;

//================================================================================
    // One frame, width by height, BGRx on a little-endian machine.
    QImage renderFrame();
//================================================================================
    // Value painted into the timing block of the last frame, or -1.
    int timingValue() const;
//================================================================================
    // Milliseconds since the epoch painted on the last frame, or -1.
    qint64 displayEpochMs() const;

private:
    HeadlessConfig m_config;
    ClockWidget* m_clock = nullptr;
};

//================================================================================
// Runs a headless source until it is told to stop. Frames go to the output in
// the config. Returns the process exit code: 0 for a normal stop, 2 for bad
// settings, 3 when the machine has no fonts, 4 when the output cannot be opened.
int runHeadless(const HeadlessConfig& config);
