// The re-discovery contract, which is mostly about what it must NOT do.
//
// Re-discovery runs while a client is already failing, so every failure mode
// here is a second failure landing on top of a first. It must not throw, must
// not move the client twice for one outage, and must not report success when it
// changed nothing — a caller that believes it recovered stops retrying.
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "crowdy/graphql/rediscover.hpp"
#include "test_util.hpp"

using crowdy::graphql::addressKey;
using crowdy::graphql::RediscoveredEndpoint;
using crowdy::graphql::RediscoverCoordinator;
using crowdy::graphql::UnreachableAddresses;

namespace {

void testNoCallbackMeansNoAnswer() {
  RediscoverCoordinator coordinator;
  CHECK(!coordinator.hasCallback());
  CHECK(coordinator.attempt("42").empty());
}

void testTheAnswerIsPassedThrough() {
  RediscoverCoordinator coordinator;
  std::string sawAppId;
  coordinator.setCallback([&](const std::string& appId) {
    sawAppId = appId;
    RediscoveredEndpoint endpoint;
    endpoint.httpUrl = "https://ck-or.prod.crowdedkingdoms.com";
    endpoint.wsUrl = "wss://ck-or.prod.crowdedkingdoms.com";
    return endpoint;
  });
  const auto answer = coordinator.attempt("42");
  CHECK_EQ(sawAppId, "42");
  CHECK_EQ(answer.httpUrl, "https://ck-or.prod.crowdedkingdoms.com");
  CHECK(!answer.empty());
}

void testAnEmptyAnswerIsNotAMove() {
  RediscoverCoordinator coordinator;
  coordinator.setCallback([](const std::string&) {
    return RediscoveredEndpoint{};
  });
  CHECK(coordinator.attempt("42").empty());
}

#ifndef CROWDY_NO_EXCEPTIONS
void testAThrowingCallbackIsNotFatal() {
  // The caller is inside a reconnect path with nowhere to put a second failure.
  RediscoverCoordinator coordinator;
  coordinator.setCallback([](const std::string&) -> RediscoveredEndpoint {
    throw std::runtime_error("discovery origin is down too");
  });
  CHECK(coordinator.attempt("42").empty());

  // And the coordinator is still usable afterwards: a throw must not leave the
  // in-flight flag stuck, which would disable re-discovery for the process.
  coordinator.setCallback([](const std::string&) {
    RediscoveredEndpoint endpoint;
    endpoint.httpUrl = "https://ck-va.prod.crowdedkingdoms.com";
    return endpoint;
  });
  CHECK(!coordinator.attempt("42").empty());
}
#endif

void testConcurrentAttemptsShareOne() {
  // The subscription socket, the UDP watchdog and a failed request all notice a
  // dead endpoint at once. Without coalescing each would ask and each would
  // apply its own answer, moving a struggling client repeatedly.
  RediscoverCoordinator coordinator;
  std::atomic<int> calls{0};
  std::atomic<bool> release{false};
  coordinator.setCallback([&](const std::string&) {
    ++calls;
    // A BOUNDED wait, so that a coordinator without coalescing fails the call
    // count below instead of deadlocking. A test that hangs reports as a
    // timeout, which says far less than the assertion it replaced.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!release.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }
    RediscoveredEndpoint endpoint;
    endpoint.httpUrl = "https://ck-or.prod.crowdedkingdoms.com";
    return endpoint;
  });

  std::thread first([&] { (void)coordinator.attempt("42"); });
  // Wait until the first attempt is definitely inside the callback.
  while (calls.load(std::memory_order_acquire) == 0) {
    std::this_thread::yield();
  }
  // A second caller gets nothing rather than starting its own attempt.
  CHECK(coordinator.attempt("42").empty());
  CHECK_EQ(calls.load(), 1);

  release.store(true, std::memory_order_release);
  first.join();

  // Once the first finished, re-discovery is available again.
  release.store(true, std::memory_order_release);
  CHECK(!coordinator.attempt("42").empty());
  CHECK_EQ(calls.load(), 2);
}

void testACallerLearnsWhetherItAsked() {
  // 0.96.0: "nobody could say" and "somebody else is asking" both come back empty, and a
  // caller reporting what happened has to tell them apart.
  RediscoverCoordinator coordinator;
  bool asked = true;
  CHECK(coordinator.attempt("42", &asked).empty());
  CHECK(!asked);  // no callback

  std::atomic<bool> inside{false};
  std::atomic<bool> release{false};
  coordinator.setCallback([&](const std::string&) {
    inside.store(true, std::memory_order_release);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!release.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }
    return RediscoveredEndpoint{};
  });
  bool firstAsked = false;
  std::thread first([&] { (void)coordinator.attempt("42", &firstAsked); });
  while (!inside.load(std::memory_order_acquire)) std::this_thread::yield();
  asked = true;
  CHECK(coordinator.attempt("42", &asked).empty());
  CHECK(!asked);  // another caller's attempt is in flight
  release.store(true, std::memory_order_release);
  first.join();
  CHECK(firstAsked);  // it asked, and the answer was empty
}

void testAnAddressIsTheSameUnderEveryUrlOfIt() {
  // An instance's HTTP and WebSocket URLs, with or without the scheme's own port, a path or
  // userinfo, name one address; another port, or another host, names another.
  const std::string key = "ck-va-2.prod.crowdedkingdoms.com";
  CHECK_EQ(addressKey("https://ck-va-2.prod.crowdedkingdoms.com"), key);
  CHECK_EQ(addressKey("https://ck-va-2.prod.crowdedkingdoms.com/graphql"), key);
  CHECK_EQ(addressKey("wss://CK-VA-2.prod.CrowdedKingdoms.com/graphql?x=1"), key);
  CHECK_EQ(addressKey("https://ck-va-2.prod.crowdedkingdoms.com:443/graphql"), key);
  CHECK_EQ(addressKey("http://ck-va-2.prod.crowdedkingdoms.com:80"), key);
  CHECK_EQ(addressKey("ws://ck-va-2.prod.crowdedkingdoms.com:80/graphql"), key);
  CHECK_EQ(addressKey("https://user:secret@ck-va-2.prod.crowdedkingdoms.com/graphql"), key);
  CHECK_EQ(addressKey("ck-va-2.prod.crowdedkingdoms.com"), key);
  CHECK_EQ(addressKey("ck-va-2.prod.crowdedkingdoms.com/graphql"), key);
  CHECK_EQ(addressKey("https://ck-va-2.prod.crowdedkingdoms.com:8443"), key + ":8443");
  CHECK_EQ(addressKey("http://ck-va-2.prod.crowdedkingdoms.com:443"), key + ":443");
  CHECK_EQ(addressKey("http://localhost:3001/graphql"), std::string("localhost:3001"));
  CHECK_EQ(addressKey("http://localhost:3002/graphql"), std::string("localhost:3002"));
  CHECK_EQ(addressKey("https://[2001:db8::1]:443/graphql"), std::string("[2001:db8::1]"));
  CHECK_EQ(addressKey("https://[2001:db8::1]:8443/graphql"), std::string("[2001:db8::1]:8443"));
  CHECK(addressKey("").empty());
  CHECK(addressKey("https://").empty());
  CHECK(addressKey("https://[2001:db8::1").empty());
  CHECK(addressKey("https://ck-va-1.prod.crowdedkingdoms.com") != key);
}

void testUnreachableAddressesAreFewAndForgotten() {
  UnreachableAddresses gone;
  const std::int64_t start = 1'000'000;
  CHECK(!gone.contains("https://ck-va-1.game.invalid", start));
  gone.remember("https://ck-va-1.game.invalid/graphql", start);
  CHECK(gone.contains("wss://ck-va-1.game.invalid/graphql", start));
  CHECK(gone.contains("ck-va-1.game.invalid", start + 1));
  CHECK(!gone.contains("https://ck-va-2.game.invalid", start));
  CHECK_EQ(gone.size(start), std::size_t{1});

  // Forgotten after five minutes: an address that did not answer then may be a restarted
  // instance now.
  CHECK(gone.contains("https://ck-va-1.game.invalid", start + UnreachableAddresses::kForgetAfterMs - 1));
  CHECK(!gone.contains("https://ck-va-1.game.invalid", start + UnreachableAddresses::kForgetAfterMs));
  CHECK_EQ(gone.size(start + UnreachableAddresses::kForgetAfterMs), std::size_t{0});
  CHECK_EQ(UnreachableAddresses::kForgetAfterMs, std::int64_t{300'000});

  // Reported again, its five minutes start again.
  gone.remember("https://ck-va-1.game.invalid", start + 200'000);
  CHECK(gone.contains("https://ck-va-1.game.invalid", start + 400'000));

  // It answered: forgotten at once.
  gone.forget("wss://ck-va-1.game.invalid/graphql");
  CHECK(!gone.contains("https://ck-va-1.game.invalid", start + 200'001));

  // At most eight. The ninth takes the place of the one reported longest ago.
  UnreachableAddresses full;
  for (int i = 0; i < 8; ++i) {
    full.remember("https://ck-va-" + std::to_string(i) + ".game.invalid", start + i);
  }
  CHECK_EQ(full.size(start + 10), UnreachableAddresses::kMaxAddresses);
  full.remember("https://ck-va-0.game.invalid", start + 20);  // the first, reported again
  full.remember("https://ck-va-8.game.invalid", start + 30);
  CHECK_EQ(full.size(start + 40), std::size_t{8});
  CHECK(full.contains("https://ck-va-0.game.invalid", start + 40));
  CHECK(!full.contains("https://ck-va-1.game.invalid", start + 40));
  CHECK(full.contains("https://ck-va-8.game.invalid", start + 40));
  // Something that names no host is not remembered.
  full.remember("", start + 50);
  full.remember("https://", start + 50);
  CHECK_EQ(full.size(start + 50), std::size_t{8});
}

void testTheDefaultThresholdMatchesCrowdyJs() {
  // CrowdyJS's rediscoverAfterFailures default. Moving on the first failure
  // would relocate clients across a datacenter on any transient loss.
  CHECK_EQ(RediscoverCoordinator::kDefaultAfterFailures, 3);
}

}  // namespace

int main() {
  testNoCallbackMeansNoAnswer();
  testTheAnswerIsPassedThrough();
  testAnEmptyAnswerIsNotAMove();
#ifndef CROWDY_NO_EXCEPTIONS
  testAThrowingCallbackIsNotFatal();
#endif
  testConcurrentAttemptsShareOne();
  testACallerLearnsWhetherItAsked();
  testAnAddressIsTheSameUnderEveryUrlOfIt();
  testUnreachableAddressesAreFewAndForgotten();
  testTheDefaultThresholdMatchesCrowdyJs();
  std::puts("rediscover_test OK");
  return 0;
}
