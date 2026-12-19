// Real tray control client, no installed broker or HID access.
#include "../agent/ControlClient.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {
using namespace dfgt::ipc::control;
using dfgt::agent::ControlClient;

void Check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

enum class Scenario { Foreign, Valid, Short, WrongSequence, MissingStatus, MissingStop };

void Run(Scenario scenario, unsigned id) {
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtControlClientTest.") +
        std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(id);
    const HANDLE pipe = CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr);
    Check(pipe != INVALID_HANDLE_VALUE, "private control server");
    std::thread server([&] {
        const auto error = ConnectNamedPipe(pipe, nullptr) ? ERROR_SUCCESS : GetLastError();
        // PID rejection can close the client before this thread is scheduled.
        if (error == ERROR_NO_DATA && scenario == Scenario::Foreign) {
            CloseHandle(pipe);
            return;
        }
        Check(error == ERROR_SUCCESS || error == ERROR_PIPE_CONNECTED, "server connect");
        if (scenario == Scenario::Foreign) {
            Request request{};
            DWORD bytes{};
            Check(!ReadFile(pipe, &request, sizeof(request), &bytes, nullptr) && !bytes, "foreign pipe received no data");
            CloseHandle(pipe);
            return;
        }
        const auto receive = [&] (Command command, unsigned sequence) {
            Request request{};
            DWORD bytes{};
            Check(ReadFile(pipe, &request, sizeof(request), &bytes, nullptr) &&
                bytes == sizeof(request) && request.magic == Magic &&
                request.version == Version && request.size == sizeof(request) &&
                request.command == command && request.sequence == sequence,
                "exact request");
        };
        const auto reply = [&](Response response, bool shortReply = false) {
            DWORD written{};
            const auto size = static_cast<DWORD>(sizeof(response) - (shortReply ? 1u : 0u));
            Check(WriteFile(pipe, &response, size, &written, nullptr) && written == size,
                "send response");
        };
        receive(scenario == Scenario::MissingStop ? Command::EmergencyStop : Command::GetStatus, 1);
        Response response{};
        response.sequence = 1;
        response.status.state = DeviceState::Ready;
        response.status.connected = 1;
        if (scenario == Scenario::Valid) {
            reply(response);
            receive(Command::ApplyProfile, 2);
            response.sequence = 2;
            response.result = HRESULT_FROM_WIN32(ERROR_BUSY);
            reply(response);
            receive(Command::EmergencyStop, 3);
            response.sequence = 3;
            response.result = S_OK;
            response.status.state = DeviceState::Faulted;
            reply(response);
        } else if (scenario == Scenario::Short) {
            reply(response, true);
        } else if (scenario == Scenario::WrongSequence) {
            response.sequence = 2;
            reply(response);
        }
        // Missing reply deliberately waits for client disconnect. Other
        // failures must also disconnect, with no replay or new request.
        Request extra{};
        DWORD bytes{};
        Check(!ReadFile(pipe, &extra, sizeof(extra), &bytes, nullptr) &&
            (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_NO_DATA),
            "no additional frame; client disconnected");
        CloseHandle(pipe);
    });
    ControlClient client;
    if (scenario == Scenario::Foreign) {
        Check(client.ConnectForTest(name.c_str(), GetCurrentProcessId() + 1) == E_ACCESSDENIED &&
            !client.Connected(), "foreign broker refused");
        server.join();
        return;
    }
    Check(client.ConnectForTest(name.c_str(), GetCurrentProcessId()) == S_OK, "client connect");
    Status status{};
    status.rangeDegrees = 123;
    const auto start = GetTickCount64();
    const auto hr = scenario == Scenario::MissingStop ?
        client.EmergencyStop() : client.GetStatus(status);
    const auto elapsed = GetTickCount64() - start;
    if (scenario == Scenario::Valid) {
        Check(hr == S_OK && status.connected == 1 && status.rangeDegrees == 900 &&
            client.Connected(), "valid status");
        Profile profile{};
        Check(client.ApplyProfile(profile) == S_FALSE && client.Connected(),
            "confirmed busy remains deferrable");
        Check(client.EmergencyStop() == S_OK, "valid stop ACK");
        client.Close();
    } else {
        const auto expected = scenario == Scenario::Short ?
            HRESULT_FROM_WIN32(ERROR_INVALID_DATA) :
            scenario == Scenario::WrongSequence ? E_INVALIDARG :
            HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        Check(hr == expected && !client.Connected() && status.rangeDegrees == 123,
            "failure disconnects without updating status");
        if (scenario == Scenario::MissingStatus || scenario == Scenario::MissingStop) {
            const ULONGLONG minimum = scenario == Scenario::MissingStatus ? 900 : 1900;
            Check(elapsed >= minimum && elapsed < 6000, "missing response deadline");
        }
        Check(client.EmergencyStop() == HRESULT_FROM_WIN32(ERROR_PIPE_NOT_CONNECTED),
            "no implicit reconnect or retry");
    }
    server.join();
    std::cout << "control scenario " << id << " elapsedMs=" << elapsed << '\n';
}
}

int main() {
    unsigned id = 0;
    for (auto scenario : {Scenario::Foreign, Scenario::Valid, Scenario::Short, Scenario::WrongSequence,
                          Scenario::MissingStatus, Scenario::MissingStop})
        Run(scenario, ++id);
    return 0;
}
