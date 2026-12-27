#pragma once

#include "fleet.h"

#include <QObject>
#include <QTemporaryFile>

namespace fdm::simulator {

bool writeSingleDevice(QTemporaryFile &file, quint16 port = common::kDefaultListenPort,
                       int intervalMs = 500, int speed = 100);
common::CmdRequestPayload request(std::uint64_t id, common::CommandType type,
                                  const common::CommandParams &params, std::uint32_t device = 37);

class SimulatorTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void clocksAndConsumption();
    void hundredDevices();
    void faultsAndRecovery();
    void lowFilament();
    void insufficientFilament();
    void fractionalShortfall();
    void exactFinalStep();
    void emptyHopperCannotClear();
    void completionAndCancellation();
    void commandEvidence();
    void guardedFramesAndGaps();
    void orderedGap();
    void drainKeepsQueuedFrames();
    void startupAndSingleInstance();
    void coldStartHeartbeat();
    void reconnectHeartbeat_data();
    void reconnectHeartbeat();
    void liveAndBackfill();
    void controllerRestart();
    void lostAckAndReconciliation();
    void malformedAndShutdown();
    void diagnosticSequence();
    void shutdownDrainsCompletion();
    void shutdownAfterDataLoss();
    void shutdownTimesOut();
    void replayUsesDataSequence();
    void testControlAndRestart();
    void wireOverflow();
};

} // namespace fdm::simulator
