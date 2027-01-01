import Darwin
import Testing

struct RunnerTests {
  @Test func nativeTunnelIsAvailableToDart() throws {
    let process = try #require(dlopen(nil, RTLD_NOW))
    defer { dlclose(process) }
    for symbol in [
      "utp_default_ipv4", "utp_create", "utp_pair", "utp_connect",
      "utp_poll", "utp_stop", "utp_destroy"
    ] {
      let pointer = dlsym(process, symbol)
      #expect(pointer != nil, "Missing native entry point \(symbol)")
    }
  }
}
