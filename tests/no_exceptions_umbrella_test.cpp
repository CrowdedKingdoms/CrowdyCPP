#include <crowdy/crowdy.hpp>

#include "test_util.hpp"

#ifndef CROWDY_NO_EXCEPTIONS
#error "no_exceptions_umbrella_test must compile with CROWDY_NO_EXCEPTIONS"
#endif

int main() {
  const auto endpoint = crowdy::graphql::normalizeGraphQLWebSocketUrl(
      "https://api.example.test");
  CHECK(endpoint.ok());
  CHECK_EQ(endpoint.value(), "wss://api.example.test/graphql");
  crowdy::studio::StudioLayoutController layout;
  layout.setVisible(crowdy::studio::StudioPaneId::Agent, true);
  CHECK(layout.getState().isVisible(
      crowdy::studio::StudioPaneId::Agent));
  // The sign-in line's polled form needs no exceptions: a busy answer with a place is waited
  // on, and the next try carries its ticket.
  crowdy::graphql::GraphQLErrorDetail busy;
  busy.code = "PLATFORM_BUSY";
  busy.retryAfterMs = 1;
  busy.queueTicket = "ckq1.a.s";
  busy.queuePlace = 3;
  CHECK(crowdy::graphql::signInQueueOf({busy}).has_value());
  struct Clock final : crowdy::core::IClock {
    std::int64_t at = 0;
    std::int64_t epochMillis() const override { return at; }
    std::int64_t monotonicMillis() const override { return at; }
  } clock;
  crowdy::domains::SignInLineOptions options;
  options.clock = &clock;
  int tries = 0;
  std::string second;
  bool in = false;
  crowdy::domains::SignInLine line(
      [&](const crowdy::domains::SignInLineTry& attempt, crowdy::domains::SignInLine::Done done) {
        tries += 1;
        crowdy::graphql::GraphQLOutcome out;
        if (tries == 1) {
          out.status = crowdy::Errc::Rejected;
          out.kind = crowdy::graphql::GraphQLErrorKind::GraphQL;
          out.errors.push_back(busy);
        } else {
          second = attempt.queueTicket;
        }
        done(std::move(out), {});
      },
      [&](crowdy::graphql::GraphQLOutcome out, crowdy::domains::AppTokenResponse) { in = out.ok(); },
      options);
  line.start();
  clock.at += 199;
  line.tick();
  CHECK_EQ(tries, 1);  // never under 200 ms, whatever was asked
  clock.at += 1;
  line.tick();
  CHECK(in && tries == 2 && second == "ckq1.a.s");
  std::puts("no_exceptions_umbrella_test OK");
  return 0;
}
