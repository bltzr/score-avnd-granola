// What a host hears from Granola, a feature at a time: each test plays the
// processor as score does and measures what comes out (which sound and
// channel each grain read, where, how fast, how loud, when) rather than
// reading the processor's own state.
#include "GranolaBehaviourTest.hpp"

#include <avnd/introspection/input.hpp>
#include <avnd/introspection/output.hpp>
#include <avnd/wrappers/metadatas.hpp>

#include <functional>
#include <set>

using namespace granola_host;

namespace
{
//! The grains heard over \p seconds, once those playing now are over
std::vector<Segment> heard(Host& h, double seconds, double settle = 0.1)
{
  h.run(settle);
  h.forget();
  h.run(seconds);
  return h.segments();
}
std::vector<int> files_of(const std::vector<Segment>& segs)
{
  std::vector<int> res;
  for(auto& s : segs)
    res.push_back(s.tag >= sound_tag ? -1 : s.tag - 1);
  return res;
}
std::set<int> file_set(const std::vector<Segment>& segs)
{
  const auto f = files_of(segs);
  return {f.begin(), f.end()};
}
std::vector<double> slopes(const std::vector<Segment>& segs)
{
  std::vector<double> res;
  for(auto& s : segs)
    if(s.length >= 8)
      res.push_back(s.slope);
  return res;
}
bool all_near(const std::vector<double>& v, double want, double tol)
{
  return !v.empty() && std::ranges::all_of(v, [=](double x) { return std::abs(x - want) <= tol; });
}
std::vector<double> rels(const std::vector<Segment>& segs)
{
  std::vector<double> res;
  for(auto& s : segs)
    res.push_back(s.rel);
  return res;
}
//! A note pressed and held for \p hold seconds, its grains heard
std::vector<Segment> note_heard(Host& h, int note, double hold = 0.1, int velocity = 127)
{
  h.forget();
  h.press(note, velocity);
  h.run(hold);
  h.release(note);
  h.run(0.1);
  return h.segments();
}
}

// ---------------------------------------------------------------- Sources

TEST_CASE("Source: File plays the Sound file, Folder the folder's, the Sound file while no folder is set", "[source]")
{
  Host h;
  Folder f{3};
  f.list_into(*h.g);
  h.g->inputs.sound_file.value = "1";
  auto segs = heard(h, 0.5);
  REQUIRE(segs.size() >= 4);
  CHECK(file_set(segs) == std::set{-1});

  h.g->inputs.source.value = source_kind::Folder;
  segs = heard(h, 0.5);
  REQUIRE(segs.size() >= 4);
  CHECK(file_set(segs) == std::set{1});

  // No folder set: the host lists no file, and the Sound file plays
  h.g->inputs.sounds.value.clear();
  h.g->inputs.sounds.files = {};
  segs = heard(h, 0.5);
  REQUIRE(segs.size() >= 4);
  CHECK(file_set(segs) == std::set{-1});
}

TEST_CASE("Sound in folder: by name, by index, the last for an index past it, the first for an unknown name", "[source]")
{
  for(auto [value, want] : std::vector<std::pair<std::string, int>>{
          {"f2.wav", 2}, {"1", 1}, {"9", 3}, {"2.7", 2}, {"nope.wav", 0}, {"f3.wav", 3}})
  {
    CAPTURE(value);
    Host h;
    Folder f{4};
    h.use(f, order::Single, value);
    const auto segs = heard(h, 0.3, 0.);
    REQUIRE(segs.size() >= 10);
    CHECK(file_set(segs) == std::set{want});
  }
}

TEST_CASE("Folder listed again: the file picked by name plays on, the index names the new listing", "[source][folder]")
{
  Host h;
  Folder f{3};
  h.use(f, order::Single, "f2.wav");
  CHECK(file_set(heard(h, 0.2)) == std::set{2});
  // A file before it: it is the fourth now, and still plays
  f.add("a.wav", 9, rate / 10, 0);
  f.list_into(*h.g);
  CHECK(file_set(heard(h, 0.2)) == std::set{2});
  // By index: the second of the listing, f0 now
  h.g->inputs.sound_file.value = "1";
  CHECK(file_set(heard(h, 0.2)) == std::set{0});
  // Alphabetical goes through the new file too
  h.g->inputs.order.value = order::Alphabetical;
  CHECK(file_set(heard(h, 0.3)) == std::set{8, 0, 1, 2});
}

// ---------------------------------------------------------------- Sound Order

TEST_CASE("Sound Order Single file: every grain reads the picked file", "[order]")
{
  Host h;
  Folder f{5};
  h.use(f, order::Single, "3");
  const auto segs = heard(h, 0.5, 0.);
  REQUIRE(segs.size() >= 40);
  CHECK(file_set(segs) == std::set{3});
}

TEST_CASE("Sound Order Random: every file as often, independently", "[order]")
{
  Host h;
  Folder f{4};
  h.use(f, order::Random);
  const auto seq = files_of(heard(h, 20., 0.));
  REQUIRE(seq.size() > 1800);
  std::map<int, int> count;
  int same = 0;
  for(std::size_t k = 0; k < seq.size(); k++)
  {
    count[seq[k]]++;
    same += k > 0 && seq[k] == seq[k - 1];
  }
  for(int k = 0; k < 4; k++)
  {
    CAPTURE(k);
    CHECK(count[k] == Catch::Approx(seq.size() / 4.).epsilon(0.15));
  }
  // A file again as often as any other: a quarter of the time
  CHECK(double(same) / seq.size() == Catch::Approx(0.25).margin(0.05));
}

TEST_CASE("Sound Order Shuffle: every file once a cycle, never the same twice in a row", "[order]")
{
  for(int n : {2, 3, 5})
  {
    CAPTURE(n);
    Host h;
    Folder f{n};
    h.use(f, order::Shuffle);
    // From the first grain: the first cycle starts with it
    h.forget();
    h.run(0.0001);
    const auto seq = [&] {
      h.run(n * 0.8);
      return files_of(h.segments());
    }();
    const int cycles = int(seq.size()) / n;
    REQUIRE(cycles >= 30);
    std::set<std::vector<int>> orders;
    for(int c = 0; c < cycles; c++)
    {
      std::vector<int> cycle(seq.begin() + c * n, seq.begin() + (c + 1) * n);
      orders.insert(cycle);
      std::ranges::sort(cycle);
      std::vector<int> all(n);
      std::iota(all.begin(), all.end(), 0);
      CAPTURE(c);
      CHECK(cycle == all);
    }
    for(std::size_t k = 1; k < seq.size(); k++)
    {
      CAPTURE(k);
      CHECK(seq[k] != seq[k - 1]);
    }
    // Another order each cycle, not one again and again (two files only
    // have one that does not repeat)
    if(n > 2)
      CHECK(orders.size() > 1);
  }
}

TEST_CASE("Sound Order Alphabetical: the folder's order, around again", "[order]")
{
  Host h;
  Folder f{4};
  h.use(f, order::Alphabetical);
  h.forget();
  h.run(0.5);
  const auto seq = files_of(h.segments());
  REQUIRE(seq.size() >= 40);
  const int first = seq[0];
  for(std::size_t k = 0; k < seq.size(); k++)
  {
    CAPTURE(k);
    CHECK(seq[k] == int(first + k) % 4);
  }
}

TEST_CASE("Sound Order Ping-pong: to the last and back, the ends once", "[order]")
{
  Host h;
  Folder f{4};
  h.use(f, order::PingPong);
  h.forget();
  h.run(0.0001);
  h.run(0.5);
  const auto seq = files_of(h.segments());
  REQUIRE(seq.size() >= 30);
  const std::vector<int> period{0, 1, 2, 3, 2, 1};
  // The first grain may be lost to the cut: where in the period it starts
  const auto at = [&](int p) {
    for(int k = 0; k < 12; k++)
      if(seq[k] != period[(p + k) % 6])
        return false;
    return true;
  };
  int phase = -1;
  for(int p = 0; p < 6 && phase < 0; p++)
    if(at(p))
      phase = p;
  REQUIRE(phase >= 0);
  for(std::size_t k = 0; k < seq.size(); k++)
  {
    CAPTURE(k);
    CHECK(seq[k] == period[(phase + k) % 6]);
  }
}

TEST_CASE("Sound Order Random walk: a step or two either way, back from the ends, never the same file", "[order]")
{
  Host h;
  Folder f{6};
  h.use(f, order::RandomWalk, "3");
  h.forget();
  h.run(10.);
  const auto seq = files_of(h.segments());
  REQUIRE(seq.size() > 900);
  int ones = 0;
  std::set<int> seen;
  for(std::size_t k = 1; k < seq.size(); k++)
  {
    const int d = std::abs(seq[k] - seq[k - 1]);
    CAPTURE(k, seq[k - 1], seq[k]);
    CHECK((d == 1 || d == 2));
    ones += d == 1;
    seen.insert(seq[k]);
  }
  CHECK(seen == std::set{0, 1, 2, 3, 4, 5});
  CHECK(double(ones) / seq.size() == Catch::Approx(0.8).margin(0.1));
}

TEST_CASE("Sound Order By MIDI note: Low note the first file, High note the last, the keys between spread over them", "[order][midi][range]")
{
  struct expect
  {
    int low, high, files;
    std::vector<std::pair<int, int>> notes; // note, file
  };
  const std::vector<expect> cases{
      // 25 keys, 4 files: the ends, between, and clamped past them
      {48, 72, 4, {{48, 0}, {72, 3}, {56, 1}, {64, 2}, {50, 0}, {70, 3}, {30, 0}, {100, 3}}},
      // More files than keys: the ends still reach the first and last
      {48, 72, 19, {{48, 0}, {72, 18}, {60, 9}, {49, 1}}},
      // Swapped: as the other way round
      {72, 48, 4, {{48, 0}, {72, 3}, {56, 1}, {64, 2}}},
      // One key: the first file
      {60, 60, 4, {{60, 0}, {72, 0}, {40, 0}}},
      // A small keyboard of 4 keys for 4 files
      {36, 39, 4, {{36, 0}, {37, 1}, {38, 2}, {39, 3}}}};
  for(const auto& c : cases)
  {
    CAPTURE(c.low, c.high, c.files);
    Host h;
    Folder f{c.files};
    h.use(f, order::ByNote);
    h.g->inputs.low_note.value = c.low;
    h.g->inputs.high_note.value = c.high;
    h.g->inputs.on_midi.value = on_midi::Trigger;
    h.continuous(false);
    for(auto [note, file] : c.notes)
    {
      CAPTURE(note);
      const auto segs = note_heard(h, note);
      REQUIRE(!segs.empty());
      CHECK(file_set(segs) == std::set{file});
    }
  }
}

TEST_CASE("Sound Order: files not ready or failed are never read, the others play", "[order]")
{
  for(auto o : {order::Random, order::Shuffle, order::Alphabetical, order::PingPong, order::RandomWalk})
  {
    CAPTURE(int(o));
    Host h;
    Folder f{4};
    // Their data still there, as a host may keep it: not to be read
    f.status(1, halp::sound_status::loading);
    f.status(2, halp::sound_status::failed);
    h.use(f, o, "0");
    const auto segs = heard(h, 1., 0.);
    REQUIRE(segs.size() > 50);
    CHECK(file_set(segs) == std::set{0, 3});
  }
  // By MIDI note: the note's file not ready, the next one that is
  Host h;
  Folder f{4};
  f.status(1, halp::sound_status::loading);
  f.status(2, halp::sound_status::failed);
  h.use(f, order::ByNote);
  h.g->inputs.on_midi.value = on_midi::Trigger;
  h.continuous(false);
  CHECK(file_set(note_heard(h, 56)) == std::set{3});
  // Single file of a file not ready: nothing
  Host s;
  Folder g{4};
  g.status(1, halp::sound_status::loading);
  s.use(g, order::Single, "1");
  s.run(0.3);
  CHECK(s.silent());
}

// ---------------------------------------------------------------- Scan

TEST_CASE("Scan: Position moves through the region at Scan times the sound's speed", "[scan]")
{
  for(auto [scan, lo, hi] : std::vector<std::tuple<float, float, float>>{
          {1.f, 0.f, 1.f}, {0.5f, 0.f, 1.f}, {-0.5f, 0.f, 1.f}, {1.f, 0.5f, 1.f}, {2.f, 0.25f, 0.75f}})
  {
    CAPTURE(scan, lo, hi);
    Host h;
    auto& in = h.g->inputs;
    in.dur.value = 0.02f;
    in.scan.value = scan;
    in.sample_start.value = lo;
    in.sample_end.value = hi;
    h.run(0.0001);
    h.forget();
    h.run(0.6);
    const auto segs = h.segments();
    REQUIRE(segs.size() > 10);
    // Between consecutive grains, but where Scan goes around
    std::vector<double> speed;
    for(std::size_t k = 1; k < segs.size(); k++)
    {
      const double v = (segs[k].first - segs[k - 1].first) / double(segs[k].start - segs[k - 1].start);
      if(std::abs(v) < 3.)
        speed.push_back(v);
    }
    REQUIRE(speed.size() > segs.size() / 2);
    std::ranges::sort(speed);
    CHECK(speed[speed.size() / 2] == Catch::Approx(scan).margin(0.01));
    // Never outside of the region
    for(auto& s : segs)
    {
      CHECK(s.rel >= lo - 1e-3);
      CHECK(s.rel <= hi + 1e-3);
    }
  }
}

TEST_CASE("Scan Mode: around, held, or back at the region's end or where a whole grain fits", "[scan]")
{
  // Position 0.1, Duration 0.05, Scan 1 for 1.25 s: past the end
  const std::tuple<scan_mode, bool, double> expect[] = {
      {scan_mode::Loop, false, 0.40},    {scan_mode::PingPong, false, 0.55},
      {scan_mode::Straight, false, 0.95}, {scan_mode::Loop, true, 0.35},
      {scan_mode::PingPong, true, 0.65},  {scan_mode::Straight, true, 1.}};
  for(auto [mode, wrap, want] : expect)
  {
    CAPTURE(int(mode), wrap);
    Host h;
    auto& in = h.g->inputs;
    in.scan.value = 1.f;
    in.scan_mode.value = mode;
    in.loopmode.value = wrap;
    in.density.value = 0.5f;
    h.run(0.0001);
    h.forget();
    h.run(1.5);
    // The grain that starts nearest 1.25 s after the start
    const auto segs = h.segments();
    REQUIRE(!segs.empty());
    auto best = std::ranges::min_element(
        segs, {}, [](const Segment& s) { return std::abs(s.start - 1.25 * rate); });
    CAPTURE(best->start);
    const double drift = (1.25 * rate - best->start) / rate; // Scan since
    const double dir = mode == scan_mode::Straight ? 0. : (mode == scan_mode::PingPong ? -1. : 1.);
    CHECK(best->rel == Catch::Approx(want - dir * drift).margin(0.02));
  }
}

TEST_CASE("Scan in folder: Restart from Position, Continue on, Per file where that file was", "[scan][folder]")
{
  for(auto mode : {scan_in::Restart, scan_in::Continue, scan_in::PerFile})
  {
    CAPTURE(int(mode));
    Host h;
    Folder f{3, rate / 2};
    h.use(f, order::Single, "0");
    auto& in = h.g->inputs;
    in.scan.value = 1.f;
    in.dur.value = 0.02f;
    in.scan_folder.value = mode;
    h.run(0.0001);
    h.forget();
    h.run(0.2);
    const long to2 = h.now;
    in.sound_file.value = "2";
    h.run(0.1);
    const long to0 = h.now;
    in.sound_file.value = "0";
    h.run(0.1);
    const auto segs = h.segments();
    REQUIRE(segs.size() > 15);
    // Scan goes through the half-second files at their speed
    const auto went = [](long from, long to) { return double(to - from) / (rate / 2.); };
    std::map<int, const Segment*> last_of;
    int checked = 0;
    for(std::size_t k = 1; k < segs.size(); k++)
    {
      const auto& g = segs[k];
      const auto& before = segs[k - 1];
      CAPTURE(k, g.tag, g.start);
      last_of[before.tag] = &before;
      double want{};
      switch(mode)
      {
        case scan_in::Restart: {
          // From Position at the change of file
          const long from = g.start > to0 ? to0 : g.start > to2 ? to2 : -1;
          want = from < 0 || before.tag == g.tag ? before.rel + went(before.start, g.start)
                                                 : 0.1 + went(from, g.start);
          break;
        }
        case scan_in::Continue:
          want = before.rel + went(before.start, g.start);
          break;
        case scan_in::PerFile: {
          // Its own place, on by as far as Scan went since the grain before
          const auto it = last_of.find(g.tag);
          want = (it != last_of.end() ? it->second->rel : 0.1) + went(before.start, g.start);
          break;
        }
      }
      CHECK(g.rel == Catch::Approx(want).margin(0.002));
      checked++;
    }
    CHECK(checked > 15);
  }
}

TEST_CASE("Scan in folder Per file: a file's place moves only with its own grains", "[scan][folder]")
{
  // Two files in turn: each goes half as fast as Scan
  Host h;
  Folder f{2, rate};
  h.use(f, order::Alphabetical);
  auto& in = h.g->inputs;
  in.scan.value = 0.2f;
  in.dur.value = 0.01f;
  in.scan_folder.value = scan_in::PerFile;
  h.forget();
  h.run(2.);
  for(int tag : {1, 2})
  {
    CAPTURE(tag);
    std::vector<Segment> mine;
    for(auto& s : h.segments())
      if(s.tag == tag)
        mine.push_back(s);
    REQUIRE(mine.size() > 20);
    const double v = (mine.back().rel - mine.front().rel)
                     / (double(mine.back().start - mine.front().start) / rate);
    CHECK(v == Catch::Approx(0.1).margin(0.01));
  }
}

TEST_CASE("Scan in folder Per file: a file's place follows it when the folder is listed again", "[scan][folder]")
{
  Host h;
  Folder f{2, rate};
  h.use(f, order::Single, "f1.wav");
  auto& in = h.g->inputs;
  in.scan.value = 0.2f;
  in.dur.value = 0.01f;
  in.scan_folder.value = scan_in::PerFile;
  h.run(0.5); // f1 at 0.1 + 0.1
  f.add("a.wav", 9, rate, 0);
  f.list_into(*h.g);
  h.forget();
  h.run(0.05);
  const auto segs = h.segments();
  REQUIRE(!segs.empty());
  CHECK(segs.front().tag == 2);
  CHECK(segs.front().rel == Catch::Approx(0.2).margin(0.01));
}

TEST_CASE("Scan's play zone: the panel is told where Scan is, whichever files the grains play", "[scan][ui]")
{
  // The file shown plays one grain in 20: the zone still moves, 30 times a
  // second, as far each time as Scan went
  Host h;
  Folder f{20, rate};
  h.use(f, order::Random);
  h.g->inputs.scan.value = 0.25f;
  h.g->inputs.dur.value = 0.01f;
  h.forget();
  h.run(2.);
  std::vector<std::pair<long, double>> zone;
  for(std::size_t k = 0; k < h.heads.size(); k++)
    if(h.heads[k].scanning)
      zone.emplace_back(h.heads_at[k], h.heads[k].scan / G::playheads::pos_scale);
  REQUIRE(zone.size() > 50);
  for(std::size_t k = 1; k < zone.size(); k++)
  {
    const double want = 0.25 * double(zone[k].first - zone[k - 1].first) / rate;
    const double d = zone[k].second - zone[k - 1].second;
    CAPTURE(k, d, want);
    CHECK((std::abs(d - want) < 0.003 || d < -0.5));
  }

  // Where it says is where the grains of the shown file start
  Host s;
  s.g->inputs.scan.value = 0.25f;
  s.g->inputs.dur.value = 0.01f;
  s.forget();
  s.run(1.);
  const auto segs = s.segments();
  REQUIRE(segs.size() > 10);
  int compared = 0;
  for(std::size_t k = 0; k < s.heads.size(); k++)
  {
    const long at = s.heads_at[k];
    auto closest = std::ranges::min_element(segs, {}, [&](auto& g) { return std::abs(g.start - at); });
    if(std::abs(closest->start - at) > 480)
      continue;
    CHECK(s.heads[k].scan / G::playheads::pos_scale == Catch::Approx(closest->rel).margin(0.01));
    compared++;
  }
  CHECK(compared > 5);
}

// ---------------------------------------------------------------- On MIDI

TEST_CASE("On MIDI Nothing: notes play nothing and transpose nothing", "[midi]")
{
  Host h;
  h.g->inputs.on_midi.value = on_midi::Nothing;
  h.g->inputs.dur.value = 0.02f;
  h.continuous(false);
  h.run(0.1);
  h.forget();
  h.press(72);
  h.run(0.3);
  CHECK(h.silent());
  h.continuous(true);
  const auto segs = heard(h, 0.3);
  CHECK(all_near(slopes(segs), 1., 0.002));
}

TEST_CASE("On MIDI Trigger: a held note plays grains at Pitch, not transposed, none once released", "[midi]")
{
  Host h;
  h.g->inputs.on_midi.value = on_midi::Trigger;
  h.g->inputs.rate.value = 1.5f;
  h.g->inputs.dur.value = 0.02f;
  h.continuous(false);
  h.run(0.1);
  CHECK(h.silent());
  for(int n : {48, 72, 60})
  {
    CAPTURE(n);
    const auto segs = note_heard(h, n, 0.2);
    REQUIRE(segs.size() >= 4);
    CHECK(all_near(slopes(segs), 1.5, 0.003));
    h.forget();
    h.run(0.2);
    CHECK(h.silent());
  }
}

TEST_CASE("On MIDI Trigger and set pitch: a held note plays grains at its pitch, at the pace its pitch makes", "[midi]")
{
  for(auto [n, ratio] : std::vector<std::pair<int, double>>{{72, 2.}, {48, 0.5}, {60, 1.}, {67, std::exp2(7. / 12.)}})
  {
    CAPTURE(n);
    Host h;
    h.g->inputs.on_midi.value = on_midi::TriggerPitch;
    h.g->inputs.dur.value = 0.02f;
    h.continuous(false);
    const auto segs = note_heard(h, n, 0.5);
    REQUIRE(segs.size() >= 3);
    CHECK(all_near(slopes(segs), ratio, 0.003 * ratio));
    // 960 samples of the sound a grain, a grain's length between two
    for(std::size_t k = 1; k < segs.size(); k++)
      CHECK(segs[k].start - segs[k - 1].start == Catch::Approx(1920. / ratio).margin(1.5));
    h.forget();
    h.run(0.2);
    CHECK(h.silent());
  }
}

TEST_CASE("On MIDI Set pitch: Continuous's grains at the pitch of the last note, kept once released", "[midi]")
{
  Host h;
  h.g->inputs.on_midi.value = on_midi::SetPitch;
  h.g->inputs.dur.value = 0.02f;
  CHECK(all_near(slopes(heard(h, 0.2, 0.)), 1., 0.002));
  h.press(67);
  CHECK(all_near(slopes(heard(h, 0.2)), std::exp2(7. / 12.), 0.003));
  h.press(72);
  CHECK(all_near(slopes(heard(h, 0.2)), 2., 0.004));
  // The one held before, then none held: the last one
  h.release(72);
  CHECK(all_near(slopes(heard(h, 0.2)), std::exp2(7. / 12.), 0.003));
  h.release(67);
  CHECK(all_near(slopes(heard(h, 0.3)), std::exp2(7. / 12.), 0.003));
  // No grain of the notes themselves
  h.continuous(false);
  h.run(0.1);
  h.forget();
  h.press(60);
  h.run(0.3);
  CHECK(h.silent());
}

TEST_CASE("On MIDI Set position: Continuous's grains at the note's place in the range, kept once released", "[midi][position][range]")
{
  struct expect
  {
    int low, high;
    std::vector<std::pair<int, double>> notes; // note, place
  };
  const std::vector<expect> cases{
      // The default range, 25 keys: Low at the start, High at the last slice
      {48, 72, {{48, 0.}, {72, 24. / 25.}, {60, 12. / 25.}, {30, 0.}, {100, 24. / 25.}}},
      {60, 83, {{66, 6. / 24.}, {61, 1. / 24.}, {83, 23. / 24.}}},
      {72, 48, {{48, 0.}, {72, 24. / 25.}}},
      {60, 60, {{60, 0.}, {72, 0.}, {20, 0.}}}};
  for(auto& c : cases)
    for(auto [note, place] : c.notes)
    {
      CAPTURE(c.low, c.high, note);
      Host h;
      auto& in = h.g->inputs;
      in.on_midi.value = on_midi::SetPosition;
      in.low_note.value = c.low;
      in.high_note.value = c.high;
      in.pos.value = 0.f;
      in.dur.value = 0.02f;
      // In a region: the place is a part of it
      in.sample_start.value = 0.2f;
      in.sample_end.value = 0.7f;
      h.press(note);
      auto segs = heard(h, 0.2);
      REQUIRE(segs.size() > 3);
      CHECK(all_near(rels(segs), 0.2 + 0.5 * place, 0.002));
      h.release(note);
      segs = heard(h, 0.2);
      REQUIRE(segs.size() > 3);
      CHECK(all_near(rels(segs), 0.2 + 0.5 * place, 0.002));
    }
  // No grain of the notes themselves
  Host h;
  h.g->inputs.on_midi.value = on_midi::SetPosition;
  h.continuous(false);
  h.run(0.1);
  h.forget();
  h.press(60);
  h.run(0.3);
  CHECK(h.silent());
}

TEST_CASE("On MIDI Trigger and set position: each held note plays its own slice, at Pitch", "[midi][position][range]")
{
  Host h;
  auto& in = h.g->inputs;
  in.on_midi.value = on_midi::TriggerPosition;
  in.low_note.value = 60;
  in.high_note.value = 83;
  in.pos.value = 0.f;
  in.dur.value = 0.01f;
  in.rate.value = 0.75f;
  in.density.value = 0.25f;
  h.continuous(false);
  // Their grains play at once: seen as they start, a sample at a time
  h.block = 1;
  h.forget();
  h.press(61);
  h.press(70);
  h.run(0.5);
  h.release(61);
  h.release(70);
  h.run(0.2);
  REQUIRE(h.started.size() > 8);
  std::map<long, int> places;
  for(auto& s : h.started)
  {
    const long k = std::lround(s.pos * 24.);
    places[k]++;
    CHECK(s.pos == Catch::Approx(k / 24.).margin(2e-4));
    CHECK(s.speed == Catch::Approx(0.75).margin(1e-3));
  }
  REQUIRE(places.size() == 2);
  CHECK(places.contains(1));
  CHECK(places.contains(10));
  h.block = 64;
  h.forget();
  h.run(0.3);
  CHECK(h.silent());
}

TEST_CASE("On MIDI with a note's place: Position and Scan are offsets from it", "[midi][position][offset]")
{
  const auto host = [](on_midi m) {
    auto h = std::make_unique<Host>();
    auto& in = h->g->inputs;
    in.on_midi.value = m;
    in.low_note.value = 60;
    in.high_note.value = 83;
    in.dur.value = 0.01f;
    return h;
  };
  SECTION("Position moves the note's place by its amount, latched too")
  {
    auto h = host(on_midi::SetPosition);
    h->g->inputs.pos.value = 0.2f;
    h->press(66);
    CHECK(all_near(rels(heard(*h, 0.2)), 0.25 + 0.2, 0.002));
    h->release(66);
    CHECK(all_near(rels(heard(*h, 0.2)), 0.25 + 0.2, 0.002));
    // Position 0: the note's place itself
    h->g->inputs.pos.value = 0.f;
    CHECK(all_near(rels(heard(*h, 0.2)), 0.25, 0.002));
  }
  SECTION("Scan moves on from the note's place, across notes, a note resetting nothing")
  {
    auto h = host(on_midi::SetPosition);
    auto& in = h->g->inputs;
    in.pos.value = 0.f;
    in.scan.value = 0.25f;
    h->press(62); // 2 / 24
    h->forget();
    h->run(0.4);
    auto segs = h->segments();
    REQUIRE(segs.size() > 10);
    // From the note's place, at Scan's speed
    const double v = (segs.back().rel - segs.front().rel)
                     / (double(segs.back().start - segs.front().start) / rate);
    CHECK(v == Catch::Approx(0.25).margin(0.005));
    // A copy: segs is reassigned below, and a reference would point into the
    // vector it frees
    const auto last = segs.back();
    // Another note: its place, plus as far as Scan went
    h->press(68); // 8 / 24
    h->forget();
    h->run(0.1);
    segs = h->segments();
    REQUIRE(!segs.empty());
    const double went = 0.25 * double(segs.front().start - last.start) / rate;
    CHECK(segs.front().rel == Catch::Approx(last.rel + 6. / 24. + went).margin(0.003));
  }
  SECTION("Past the region's end: around, back or held as Scan Mode says")
  {
    for(auto [mode, want] : std::vector<std::pair<scan_mode, double>>{
            {scan_mode::Loop, 23. / 24. + 0.2 - 1.},
            {scan_mode::PingPong, 2. - (23. / 24. + 0.2)},
            {scan_mode::Straight, 1.}})
    {
      CAPTURE(int(mode));
      auto h = host(on_midi::SetPosition);
      h->g->inputs.scan_mode.value = mode;
      h->g->inputs.pos.value = 0.2f;
      h->press(83);
      const auto segs = heard(*h, 0.2);
      REQUIRE(!segs.empty());
      CHECK(all_near(rels(segs), want, 0.002));
    }
  }
  SECTION("Trigger and set position: each note its own place plus the same offset")
  {
    auto h = host(on_midi::TriggerPosition);
    h->g->inputs.pos.value = 0.3f;
    h->g->inputs.density.value = 0.25f;
    h->continuous(false);
    h->block = 1;
    h->forget();
    h->press(61);
    h->press(70);
    h->run(0.5);
    REQUIRE(h->started.size() > 8);
    std::set<long> places;
    for(auto& s : h->started)
    {
      const double k = (s.pos - 0.3) * 24.;
      CHECK(k == Catch::Approx(std::round(k)).margin(5e-3));
      places.insert(std::lround(k));
    }
    CHECK(places == std::set<long>{1, 10});
  }
  SECTION("The play zone shows where the grains start")
  {
    auto h = host(on_midi::SetPosition);
    h->g->inputs.pos.value = 0.2f;
    h->press(66);
    h->run(0.2);
    REQUIRE(!h->heads.empty());
    CHECK(h->heads.back().scanning);
    CHECK(h->heads.back().scan / G::playheads::pos_scale == Catch::Approx(0.45).margin(0.002));
  }
  SECTION("The other modes: Position as before")
  {
    for(auto m : {on_midi::Nothing, on_midi::SetPitch, on_midi::TriggerPitch})
    {
      CAPTURE(int(m));
      auto h = host(m);
      h->g->inputs.pos.value = 0.2f;
      h->press(66);
      const auto segs = heard(*h, 0.2);
      REQUIRE(!segs.empty());
      CHECK(all_near(rels(segs), 0.2, 0.002));
    }
  }
}

TEST_CASE("On MIDI's latch: a file picked by hand or another Sound Order ends it, stopping and starting keep it", "[midi]")
{
  const double up7 = std::exp2(7. / 12.);
  Host h;
  Folder f{3};
  h.use(f, order::Single, "0");
  h.g->inputs.on_midi.value = on_midi::SetPitch;
  h.g->inputs.dur.value = 0.2f;
  const auto latch = [&] {
    h.press(67);
    h.run(0.05);
    h.release(67);
    REQUIRE(all_near(slopes(heard(h, 0.3)), up7, 0.004));
  };
  latch();
  h.g->inputs.sound_file.value = "1";
  CHECK(all_near(slopes(heard(h, 0.3)), 1., 0.002));
  latch();
  h.g->inputs.order.value = order::Alphabetical;
  CHECK(all_near(slopes(heard(h, 0.3)), 1., 0.002));
  latch();
  h.continuous(false);
  h.run(0.2);
  h.continuous(true);
  CHECK(all_near(slopes(heard(h, 0.3)), up7, 0.004));
}

TEST_CASE("By MIDI note whatever On MIDI says: with Nothing, notes pick the file of Continuous", "[midi][order]")
{
  Host h;
  Folder f{4};
  h.use(f, order::ByNote);
  h.g->inputs.on_midi.value = on_midi::Nothing;
  CHECK(file_set(heard(h, 0.2, 0.)) == std::set{0});
  h.press(64); // file 2 of 4 over 48 to 72
  auto segs = heard(h, 0.2);
  CHECK(file_set(segs) == std::set{2});
  CHECK(all_near(slopes(segs), 1., 0.002));
  h.release(64);
  CHECK(file_set(heard(h, 0.2)) == std::set{2});
  // And no grain of the notes
  h.continuous(false);
  h.run(0.1);
  h.forget();
  h.press(72);
  h.run(0.2);
  CHECK(h.silent());
}

TEST_CASE("Velocity: a note's grains at 1 - amount (1 - (velocity / 127)^2), each from its start", "[midi][velocity]")
{
  const auto level = [](float amount, int vel, on_midi mode) {
    Host h{1., 1, 0.5f};
    h.g->inputs.velocity.value = amount;
    h.g->inputs.on_midi.value = mode;
    h.g->inputs.dur.value = 0.02f;
    const bool set = mode == on_midi::SetPitch || mode == on_midi::SetPosition;
    h.continuous(set);
    h.run(0.1);
    h.press(60, vel);
    if(set)
    {
      // Released: the latched note's velocity still
      h.run(0.01);
      h.release(60);
    }
    h.run(0.1);
    h.forget();
    h.run(0.3);
    std::set<long> res;
    for(double l : h.levels())
      res.insert(std::lround(l / 0.5 * 1e4));
    return res;
  };
  const double c64 = (64. / 127.) * (64. / 127.);
  const auto q = [](double v) { return std::set<long>{std::lround(v * 1e4)}; };
  CHECK(level(0.f, 64, on_midi::Trigger) == q(1.));
  CHECK(level(1.f, 127, on_midi::Trigger) == q(1.));
  CHECK(level(1.f, 64, on_midi::Trigger) == q(c64));
  CHECK(level(0.5f, 64, on_midi::TriggerPitch) == q(1. - 0.5 * (1. - c64)));
  CHECK(level(1.f, 32, on_midi::TriggerPosition) == q((32. / 127.) * (32. / 127.)));
  CHECK(level(1.f, 64, on_midi::SetPitch) == q(c64));
  CHECK(level(0.25f, 64, on_midi::SetPosition) == q(1. - 0.25 * (1. - c64)));

  // A grain keeps the level it starts with: another note mid-grain sets the
  // next grains' level, not its own
  Host h{1., 1, 0.5f};
  h.g->inputs.on_midi.value = on_midi::SetPitch;
  h.g->inputs.dur.value = 0.3f;
  h.continuous(false);
  h.forget();
  h.run(0.01);
  h.press(60, 127);
  h.continuous(true);
  h.run(0.05);
  h.press(62, 64);
  h.run(1.5);
  const auto runs = h.runs();
  REQUIRE(runs.size() >= 2);
  for(auto& r : runs)
  {
    const auto [lo, hi] = std::ranges::minmax(r);
    CHECK(lo == hi);
  }
  CHECK(runs[0].front() / 0.5 == Catch::Approx(1.).margin(1e-6));
  CHECK(runs[1].front() / 0.5 == Catch::Approx(c64).margin(1e-6));
}

// ---------------------------------------------------------------- Keep time

TEST_CASE("Keep time: a grain lasts Duration at any pitch, reading as much faster", "[keep-time]")
{
  for(float pitch : {0.5f, 1.f, 2.f})
    for(bool keep : {false, true})
    {
      CAPTURE(pitch, keep);
      Host h{2.};
      h.g->inputs.keep_time.value = keep;
      h.g->inputs.rate.value = pitch;
      const auto segs = heard(h, 1.5, 0.);
      REQUIRE(segs.size() >= 3);
      // 0.05 of 2 s: 4800 samples at speed 1
      const double want = keep ? 4800. : 4800. / pitch;
      for(auto& s : segs)
      {
        CHECK(s.length == Catch::Approx(want).margin(2));
        CHECK(s.slope == Catch::Approx(pitch).margin(0.002));
      }
      // As often at any pitch: a grain's length, then as long without one
      for(std::size_t k = 1; k < segs.size(); k++)
        CHECK(segs[k].start - segs[k - 1].start == Catch::Approx(2. * want).margin(1.5));
    }
}

TEST_CASE("Keep time: notes of any pitch play their grains at the same instants", "[keep-time][midi]")
{
  for(bool keep : {true, false})
  {
    CAPTURE(keep);
    Host h;
    h.g->inputs.keep_time.value = keep;
    h.g->inputs.on_midi.value = on_midi::TriggerPitch;
    h.continuous(false);
    h.press(48);
    h.press(72);
    h.run(1.);
    std::vector<long> starts;
    for(auto& s : h.started)
      starts.push_back(s.at);
    std::ranges::sort(starts);
    REQUIRE(starts.size() >= 8);
    bool paired = starts.size() % 2 == 0;
    for(std::size_t k = 0; paired && k + 1 < starts.size(); k += 2)
      paired = starts[k + 1] - starts[k] <= 1;
    CHECK(paired == keep);
  }
}

TEST_CASE("Keep time: a fast grain ends at the region's end, or with Wrap at end reads it once at most", "[keep-time]")
{
  for(bool wrap : {false, true})
  {
    CAPTURE(wrap);
    Host h;
    auto& in = h.g->inputs;
    in.keep_time.value = true;
    in.rate.value = 8.f;
    in.pos.value = 0.8f;
    in.dur.value = wrap ? 0.5f : 0.1f;
    in.loopmode.value = wrap;
    in.density.value = 0.25f;
    h.forget();
    h.run(5.);
    REQUIRE(!h.runs().empty());
    for(auto& s : h.runs())
      CHECK(double(s.size()) == Catch::Approx(wrap ? rate / 8. : 0.2 * rate / 8.).margin(3));
  }
}

// ---------------------------------------------------------------- Grain clock

TEST_CASE("Density: grains a grain's length apart divided by it, past whole samples", "[timing]")
{
  for(float d : {0.5f, 2.f, 4.f, 8.f})
  {
    CAPTURE(d);
    Host h;
    h.g->inputs.density.value = d;
    h.run(1.);
    std::vector<long> at;
    for(auto& s : h.started)
      at.push_back(s.at);
    REQUIRE(at.size() > 4);
    for(std::size_t k = 1; k < at.size(); k++)
      CHECK(at[k] - at[k - 1] == Catch::Approx(2400. / d).margin(1));
  }
  // An interval of 1.5 samples: as many grains, not one every 2
  Host h;
  h.block = 16;
  h.g->inputs.dur.value = 24.f / rate;
  h.g->inputs.density.value = 16.f;
  h.run(0.1);
  h.forget();
  h.run(1.);
  CHECK(double(h.started.size()) == Catch::Approx(rate / 1.5).epsilon(0.01));
}

TEST_CASE("Density is sample-accurate; 0 makes no grain, and any value above it one at once", "[timing]")
{
  Host h;
  h.block = 512;
  h.g->inputs.density.value = 0.f;
  h.run(0.5);
  CHECK(h.silent());
  CHECK(h.started.empty());
  // A value at sample 300 of a tick: the first grain there
  const long tick_at = h.now;
  h.g->inputs.density.values[300] = 4.f;
  h.tick();
  h.g->inputs.density.value = 4.f;
  h.run(0.2);
  REQUIRE(!h.started.empty());
  CHECK(h.started.front().at == tick_at + 300);
  // From 4 to 1 at sample 100 of a tick: the next interval from there
  h.forget();
  h.g->inputs.density.values[100] = 1.f;
  const long changed = h.now + 100;
  h.tick();
  h.g->inputs.density.value = 1.f;
  h.run(0.5);
  REQUIRE(h.started.size() >= 2);
  for(std::size_t k = 1; k < h.started.size(); k++)
    if(h.started[k - 1].at >= changed)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(2400.).margin(1));
}

TEST_CASE("Density Deviation: intervals 2^N(0, d / 2) times as long, as many shorter as longer", "[timing]")
{
  for(float dev : {0.4f, 1.f})
  {
    CAPTURE(dev);
    Host h;
    h.g->inputs.density.value = 4.f;
    h.g->inputs.dens_j.value = dev;
    h.run(12.);
    std::vector<double> oct;
    for(std::size_t k = 1; k < h.started.size(); k++)
      oct.push_back(std::log2(double(h.started[k].at - h.started[k - 1].at) / 600.));
    REQUIRE(oct.size() > 500);
    CHECK(mean(oct) == Catch::Approx(0.).margin(0.06));
    CHECK(stddev(oct) == Catch::Approx(dev / 2.).epsilon(0.12));
    for(double o : oct)
      CHECK(std::abs(o) <= 4. + 1e-2);
  }
}

TEST_CASE("Max Voices: never more grains at once; 0 none; past 256, 256", "[timing]")
{
  for(auto [voices, most] : std::vector<std::pair<int, int>>{{3, 3}, {1, 1}, {0, 0}, {256, 256}, {300, 256}})
  {
    CAPTURE(voices);
    Host h;
    h.g->inputs.density.value = 256.f;
    h.g->inputs.dur.value = 0.5f;
    h.voices(voices);
    h.run(1.);
    CHECK(h.most_active == most);
    CHECK(h.silent() == (most == 0));
  }
}

TEST_CASE("Continuous and Trigger: grains on their own, or one a Trigger", "[timing]")
{
  Host h;
  h.continuous(false);
  h.run(0.3);
  CHECK(h.silent());
  for(int k = 0; k < 3; k++)
  {
    h.forget();
    h.run(0.01);
    h.trigger();
    h.run(0.3);
    CHECK(h.segments().size() == 1);
  }
  // Continuous again, after a while: a grain at once, the next an interval
  // later
  for(double stopped : {0.01, 0.033, 0.3})
  {
    CAPTURE(stopped);
    h.continuous(false);
    h.run(stopped);
    h.forget();
    const long on = h.now;
    h.continuous(true);
    h.run(0.5);
    REQUIRE(h.started.size() >= 4);
    CHECK(h.started[0].at == on);
    for(std::size_t k = 1; k < h.started.size(); k++)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(4800).margin(1));
  }
}

// ---------------------------------------------------------------- Grain

TEST_CASE("Position and Duration: where grains start and how much they read, parts of the region", "[grain]")
{
  for(auto [lo, hi] : std::vector<std::pair<float, float>>{{0.f, 1.f}, {0.2f, 0.6f}, {0.6f, 0.2f}})
  {
    CAPTURE(lo, hi);
    Host h;
    auto& in = h.g->inputs;
    in.pos.value = 0.3f;
    in.dur.value = 0.1f;
    in.sample_start.value = lo;
    in.sample_end.value = hi;
    const auto segs = heard(h, 1., 0.);
    REQUIRE(segs.size() >= 3);
    const double a = std::min(lo, hi), len = std::abs(hi - lo);
    for(auto& s : segs)
    {
      CHECK(s.rel == Catch::Approx(a + 0.3 * len).margin(1e-3));
      CHECK(s.length == Catch::Approx(0.1 * len * rate).margin(2));
    }
  }
}

TEST_CASE("Position and Duration Deviations: N(0, d / 4) of the region around them", "[grain]")
{
  Host h{0.25};
  auto& in = h.g->inputs;
  in.pos.value = 0.4f;
  in.dur.value = 0.2f;
  in.pos_j.value = 0.4f;
  in.dur_j.value = 0.2f;
  const auto segs = heard(h, 60., 0.);
  REQUIRE(segs.size() > 250);
  std::vector<double> starts, lengths;
  for(auto& s : segs)
  {
    starts.push_back(s.rel);
    lengths.push_back(double(s.length) / (0.25 * rate));
  }
  CHECK(mean(starts) == Catch::Approx(0.4).margin(0.015));
  CHECK(stddev(starts) == Catch::Approx(0.1).epsilon(0.12));
  CHECK(mean(lengths) == Catch::Approx(0.2).margin(0.01));
  CHECK(stddev(lengths) == Catch::Approx(0.05).epsilon(0.12));
}

TEST_CASE("Sample Start and End: no grain reads outside of the region, whatever moves them", "[grain][region]")
{
  Host h;
  auto& in = h.g->inputs;
  in.sample_start.value = 0.6f;
  in.sample_end.value = 0.3f;
  in.pos_j.value = 1.f;
  in.dur.value = 0.5f;
  in.dur_j.value = 1.f;
  in.reverse_chance.value = 0.5f;
  in.scan.value = 1.3f;
  in.rate.value = 1.7f;
  in.rate_j.value = 1.f;
  h.voices(1);
  h.forget();
  h.run(5.);
  const double lo = 0.3 * (rate - 1) - 1., hi = 0.6 * (rate - 1) + 1.;
  long read = 0;
  for(double v : h.rec[0])
    if(v != 0.)
    {
      const double i = (v - sound_tag) * 2. * rate;
      read++;
      if(i < lo || i > hi)
      {
        CAPTURE(i);
        CHECK(false);
        break;
      }
    }
  CHECK(read > rate);
}

TEST_CASE("Wrap at end: a grain past the region's end goes on from its start", "[grain][region]")
{
  for(bool wrap : {false, true})
  {
    CAPTURE(wrap);
    Host h;
    auto& in = h.g->inputs;
    in.sample_start.value = 0.2f;
    in.sample_end.value = 0.6f;
    in.pos.value = 0.9f; // 0.56
    in.dur.value = 0.3f; // 0.12
    in.loopmode.value = wrap;
    in.density.value = 0.25f;
    h.forget();
    h.run(1.);
    const auto runs = h.runs();
    REQUIRE(!runs.empty());
    for(auto& r : runs)
    {
      CHECK(double(r.size()) == Catch::Approx(wrap ? 0.12 * rate : 0.04 * rate).margin(2));
      // The last sample read: past the start of the region, with Wrap at end
      const double last = (r[r.size() - 2] - sound_tag) * 2. * rate / (rate - 1);
      CHECK(last == Catch::Approx(wrap ? 0.28 : 0.6).margin(0.002));
    }
  }
}

TEST_CASE("Reverse Chance: as many grains backwards", "[grain][pitch]")
{
  for(float chance : {0.f, 0.25f, 0.75f, 1.f})
  {
    CAPTURE(chance);
    Host h;
    h.g->inputs.reverse_chance.value = chance;
    h.g->inputs.pos.value = 0.5f;
    h.g->inputs.dur.value = 0.005f;
    const auto segs = heard(h, 40., 0.);
    REQUIRE(segs.size() > 300);
    int back = 0;
    for(auto& s : segs)
    {
      CHECK(std::abs(s.slope) == Catch::Approx(1.).margin(0.01));
      back += s.slope < 0.;
    }
    CHECK(double(back) / segs.size() == Catch::Approx(chance).margin(0.06));
  }
}

TEST_CASE("Pitch, Pitch Deviation, in Semitones: how fast each grain reads", "[grain][pitch]")
{
  for(float p : {0.25f, 0.75f, 1.f, 3.f})
  {
    CAPTURE(p);
    Host h;
    h.g->inputs.rate.value = p;
    h.g->inputs.dur.value = 0.02f;
    CHECK(all_near(slopes(heard(h, 1., 0.)), p, 0.002 * p));
  }
  // As a ratio: Pitch + N(0, d / 4)
  {
    Host h;
    h.g->inputs.rate.value = 1.f;
    h.g->inputs.rate_j.value = 0.4f;
    h.g->inputs.dur.value = 0.005f;
    h.g->inputs.density.value = 0.2f;
    const auto s = slopes(heard(h, 30., 0.));
    REQUIRE(s.size() > 300);
    CHECK(mean(s) == Catch::Approx(1.).margin(0.015));
    CHECK(stddev(s) == Catch::Approx(0.1).epsilon(0.12));
  }
  // In semitones: whole ones, both ways, 3 of deviation at 0.5
  {
    Host h;
    h.g->inputs.rate.value = 1.f;
    h.g->inputs.rate_j.value = 0.5f;
    h.g->inputs.rate_j_semitones.value = true;
    h.g->inputs.dur.value = 0.005f;
    h.g->inputs.density.value = 0.1f;
    const auto s = slopes(heard(h, 60., 0.));
    REQUIRE(s.size() > 300);
    std::vector<double> semis;
    for(double v : s)
    {
      const double k = 12. * std::log2(v);
      CHECK(std::abs(k - std::round(k)) < 0.03);
      semis.push_back(std::round(k));
    }
    CHECK(mean(semis) == Catch::Approx(0.).margin(0.4));
    CHECK(stddev(semis) == Catch::Approx(3.).epsilon(0.12));
  }
}

TEST_CASE("Interpolation: None holds samples, Linear and Cubic go between, Cubic closer to a curve", "[grain]")
{
  // A sine to read at 0.37: grain sample k reads the sound at its start
  // plus 0.37 k, from Position, a part of the sound's last sample
  constexpr double period = 32.;
  const auto sine = [](double i) { return 0.5 * std::sin(2. * M_PI * i / period); };
  const auto error = [&](interp mode) {
    Host h;
    h.fill(0, sine);
    h.g->inputs.interp_type.value = mode;
    h.g->inputs.rate.value = 0.37f;
    h.g->inputs.dur.value = 0.005f;
    h.forget();
    h.run(0.5);
    const double start = double(0.1f) * (rate - 1);
    double e = 0.;
    long n = 0;
    for(auto& st : h.started)
    {
      const long at = st.at - h.rec_from;
      if(at < 0)
        continue;
      for(long k = 0; k < 200; k++, n++)
        e = std::max(e, std::abs(h.rec[0][at + k] - sine(start + k * double(0.37f))));
    }
    REQUIRE(n > 1000);
    return e;
  };
  const double none = error(interp::None), linear = error(interp::Linear),
               cubic = error(interp::Cubic);
  CAPTURE(none, linear, cubic);
  // None: off by up to a sample's step of the sine; Linear by the curve
  // between two samples; Cubic far less
  CHECK(none > 0.05);
  CHECK(linear > 1e-3);
  CHECK(linear < 0.003);
  CHECK(cubic < linear / 4.);
}

TEST_CASE("Window: its shape over each grain, peaking at 1, tilted by x", "[grain][window]")
{
  // A constant sound: the output is the window
  const auto envelope = [](window_mode mode, float x, float y) {
    Host h{1., 1, 1.f};
    h.g->inputs.window_mode.value = mode;
    h.g->inputs.win_coefs.value = {x, y};
    h.g->inputs.dur.value = 0.05f;
    h.forget();
    h.run(0.3);
    const auto runs = h.runs();
    REQUIRE(!runs.empty());
    return runs.front();
  };
  for(auto mode : {window_mode::Beta, window_mode::Cos, window_mode::Kuma})
  {
    CAPTURE(int(mode));
    const auto mid = envelope(mode, 0.5f, 0.05f);
    const auto peak = std::ranges::max_element(mid);
    CHECK(*peak == Catch::Approx(1.).margin(0.01));
    CHECK(mid.front() < 0.1);
    CHECK(mid.back() < 0.1);
    CHECK(double(mid.size()) == Catch::Approx(2400.).margin(3));
    if(mode != window_mode::Kuma)
      CHECK(double(peak - mid.begin()) / mid.size() == Catch::Approx(0.5).margin(0.03));
    // Tilted: the peak earlier towards x = 0, later towards x = 1
    const auto early = envelope(mode, 0.15f, 0.1f), late = envelope(mode, 0.85f, 0.1f);
    const double at_early = double(std::ranges::max_element(early) - early.begin()) / early.size();
    const double at_late = double(std::ranges::max_element(late) - late.begin()) / late.size();
    CAPTURE(at_early, at_late);
    CHECK(at_early < 0.4);
    CHECK(at_late > 0.6);
    // At the bottom of the pad: flat
    for(double v : envelope(mode, 0.5f, 0.f))
      CHECK(v == Catch::Approx(1.).margin(1e-6));
  }
}

TEST_CASE("Gain and Gain Deviation: the level, some grains lower and none louder", "[grain][output]")
{
  for(float g : {0.25f, 1.f, 3.f})
  {
    CAPTURE(g);
    Host h{1., 1, 0.5f};
    h.g->inputs.gain.value = g;
    for(double l : (h.run(0.5), h.levels()))
      CHECK(l == Catch::Approx(0.5 * g).epsilon(1e-6));
  }
  Host h{1., 1, 0.5f};
  h.g->inputs.gain_j.value = 1.f;
  h.g->inputs.dur.value = 0.005f;
  h.forget();
  h.run(20.);
  std::vector<double> db;
  for(double l : h.levels())
  {
    CHECK(l <= 0.5 + 1e-9);
    db.push_back(20. * std::log10(l / 0.5));
  }
  REQUIRE(db.size() > 300);
  std::ranges::sort(db);
  // -24 |N(0, 1)| dB: its median 0.674 of 24 down
  CHECK(db[db.size() / 2] == Catch::Approx(-0.674 * 24.).margin(1.5));
}

TEST_CASE("Spread: in every output alike, between two neighbours at the same power, or in one", "[grain][output]")
{
  for(float spread : {0.f, 0.5f, 1.f, 1.5f, 2.f})
  {
    CAPTURE(spread);
    Host h{1., 1, 1.f};
    h.g->inputs.out_channels.value = 4;
    h.g->inputs.spread.value = spread;
    h.g->inputs.dur.value = 0.005f;
    h.run(0.01);
    h.forget();
    h.run(3.);
    REQUIRE(h.rec.size() >= 4);
    std::set<int> loudest;
    int grains = 0;
    for(auto& s : h.started)
    {
      const long mid = s.at + 100 - h.rec_from;
      if(mid >= (long)h.rec[0].size())
        continue;
      grains++;
      std::array<double, 4> l;
      for(int c = 0; c < 4; c++)
        l[c] = h.rec[c][mid];
      const double all = std::ranges::min(l);
      int lit = 0;
      double pair_power = 0.;
      for(int c = 0; c < 4; c++)
        if(l[c] > all + 1e-6)
        {
          lit++;
          pair_power += (l[c] - all) * (l[c] - all);
        }
      loudest.insert(int(std::ranges::max_element(l) - l.begin()));
      // What every output has: 1 - Spread, up to 1
      CHECK(all == Catch::Approx(std::max(0.f, 1.f - spread)).margin(1e-6));
      CHECK(lit <= 2);
      if(spread == 1.f)
        CHECK(pair_power == Catch::Approx(1.).margin(1e-4));
      if(spread == 2.f)
        CHECK(lit == 1);
    }
    CHECK(grains > 100);
    if(spread > 0.f)
      CHECK(loudest == std::set{0, 1, 2, 3});
  }
}

namespace
{
//! The output a grain is at, the louder of its pair; -1 for none
int output_of(const Granola::Grain::Pan& p)
{
  if(p.a < 0)
    return -1;
  return p.at_a >= p.at_b ? p.a : p.a + 1;
}
//! A Host of short grains at \p mode, \p spread over \p outs outputs
void place_grains(Host& h, channel_mode mode, float spread, int outs)
{
  h.g->inputs.channel_mode.value = mode;
  h.g->inputs.spread.value = spread;
  h.g->inputs.out_channels.value = outs;
  h.g->inputs.dur.value = 0.005f;
  // As many outputs from the first grain on, as score has them once the
  // Sound file asked for them
  h.set_outputs(h.g->output_channels(h.g->inputs.sound.channels()));
}
}

TEST_CASE("Channel Mode: a new Granola places grains at random, as before it had modes", "[output][channel-mode][defaults]")
{
  const G fresh;
  CHECK(fresh.inputs.channel_mode.value == channel_mode::Random);
  // Not in turn: the outputs of the grains in a row are not 0, 1, 2, 3...
  Host h{1., 1, 1.f};
  place_grains(h, fresh.inputs.channel_mode.value, 2.f, 4);
  h.run(3.);
  REQUIRE(h.started.size() > 100);
  int in_turn = 0;
  for(std::size_t k = 1; k < h.started.size(); k++)
    in_turn += output_of(h.started[k].pan) == (output_of(h.started[k - 1].pan) + 1) % 4;
  CHECK(in_turn < int(h.started.size()) / 2);
}

TEST_CASE("Channel Mode Circular: grain n in output n mod Output Channels, at any Spread", "[output][channel-mode]")
{
  for(float spread : {1.f, 1.5f, 2.f})
  {
    CAPTURE(spread);
    Host h{1., 1, 1.f};
    place_grains(h, channel_mode::Circular, spread, 4);
    h.run(3.);
    REQUIRE(h.started.size() > 100);
    for(std::size_t k = 0; k < h.started.size(); k++)
    {
      CAPTURE(k);
      const auto& p = h.started[k].pan;
      CHECK(output_of(p) == int(k % 4));
      // In that output alone
      CHECK(p.all == 0.f);
      CHECK(std::max(p.at_a, p.at_b) == 1.f);
      CHECK(std::min(p.at_a, p.at_b) == 0.f);
    }
    // What came out: each grain in its output only
    int heard = 0;
    for(std::size_t k = 0; k < h.started.size(); k++)
    {
      const long mid = h.started[k].at + 100 - h.rec_from;
      if(mid >= (long)h.rec[0].size())
        continue;
      heard++;
      for(int c = 0; c < 4; c++)
        CHECK(h.rec[c][mid] == Catch::Approx(c == int(k % 4) ? 1. : 0.).margin(1e-6));
    }
    CHECK(heard > 100);
  }
}

TEST_CASE("Channel Mode Circular: Spread below 1 shares a grain between every output and its own", "[output][channel-mode]")
{
  Host h{1., 1, 1.f};
  place_grains(h, channel_mode::Circular, 0.5f, 3);
  h.run(1.);
  REQUIRE(h.started.size() > 30);
  for(std::size_t k = 0; k < h.started.size(); k++)
  {
    CAPTURE(k);
    const auto& p = h.started[k].pan;
    CHECK(p.all == Catch::Approx(0.5f));
    CHECK(output_of(p) == int(k % 3));
    CHECK(std::max(p.at_a, p.at_b) == Catch::Approx(0.5f));
  }
  // Spread 0: in every output alike; the turn goes on meanwhile, so the
  // grains after it are where they would have been
  h.g->inputs.spread.value = 0.f;
  const std::size_t from = h.started.size();
  h.run(1.);
  for(std::size_t k = from; k < h.started.size(); k++)
  {
    CHECK(h.started[k].pan.all == 1.f);
    CHECK(h.started[k].pan.a == -1);
  }
  h.g->inputs.spread.value = 2.f;
  const std::size_t back = h.started.size();
  h.run(1.);
  REQUIRE(h.started.size() > back + 10);
  for(std::size_t k = back; k < h.started.size(); k++)
  {
    CAPTURE(k);
    CHECK(output_of(h.started[k].pan) == int(k % 3));
  }
}

TEST_CASE("Channel Mode Circular: Output Channels changed while it plays", "[output][channel-mode]")
{
  Host h{1., 1, 1.f};
  place_grains(h, channel_mode::Circular, 2.f, 4);
  h.run(1.);
  REQUIRE(h.started.size() > 20);
  const int last = output_of(h.started.back().pan);
  // Fewer: on in turn among them, from the first again past the last
  h.g->inputs.out_channels.value = 3;
  std::size_t from = h.started.size();
  h.run(1.);
  REQUIRE(h.started.size() > from + 20);
  CHECK(output_of(h.started[from].pan) == (last + 1 < 3 ? last + 1 : 0));
  for(std::size_t k = from + 1; k < h.started.size(); k++)
  {
    CAPTURE(k);
    const int o = output_of(h.started[k].pan);
    CHECK(o == (output_of(h.started[k - 1].pan) + 1) % 3);
  }
  // More: on from where it was, over all of them
  h.g->inputs.out_channels.value = 6;
  from = h.started.size();
  h.run(1.);
  REQUIRE(h.started.size() > from + 20);
  std::set<int> seen;
  for(std::size_t k = from + 2; k < h.started.size(); k++)
  {
    const int o = output_of(h.started[k].pan);
    seen.insert(o);
    CHECK(o == (output_of(h.started[k - 1].pan) + 1) % 6);
  }
  CHECK(seen == std::set{0, 1, 2, 3, 4, 5});
  REQUIRE((int)h.g->outputs.audio.channels == 6);
}

namespace
{
//! Whether \p p puts some of a grain in an output from \p outs on
bool reaches(const Granola::Grain::Pan& p, int outs)
{
  return p.a >= 0 && ((p.a >= outs && p.at_a != 0.f) || (p.a + 1 >= outs && p.at_b != 0.f));
}
}

TEST_CASE("Output Channels fewer while grains play: a grain in an output that goes fades out, the others play on, none is cut", "[output][channel-mode]")
{
  for(auto mode : {channel_mode::Random, channel_mode::Circular})
    for(float spread : {1.f, 0.5f})
    {
      CAPTURE(int(mode), spread);
      Host h{1., 1, 1.f};
      place_grains(h, mode, spread, 8);
      // A bell: the grains start and end without a step
      h.g->inputs.win_coefs.value = {0.5f, 0.1f};
      h.g->inputs.dur.value = 0.05f;
      h.g->inputs.density.value = 8.f;
      h.run(0.2);
      REQUIRE(int(h.g->outputs.audio.channels) == 8);
      // The case forced: a grain loud in output 3, which stays, paired with
      // output 4, which goes; and a grain just started past output 3
      const auto& grains = h.g->grains;
      const auto forced = [&] {
        bool in_3 = false, past = false;
        for(auto& g : grains)
          if(g.m_active)
          {
            in_3 |= g.m_pan.a == 3 && g.m_pan.at_a * g.m_last_win > 0.3;
            past |= g.m_pan.a >= 4 && g.m_phase_counter < 1000;
          }
        return in_3 && past;
      };
      for(int k = 0; k < 2000 && !forced(); k++)
        h.tick();
      REQUIRE(forced());
      // The grains wholly in the outputs that stay, with some time left
      std::vector<std::pair<int, Granola::Grain::Pan>> staying;
      for(std::size_t i = 0; i < grains.size(); i++)
        if(grains[i].m_active && !reaches(grains[i].m_pan, 4) && grains[i].m_phase_counter < 1000)
          staying.emplace_back(int(i), grains[i].m_pan);

      const long change = h.now - h.rec_from;
      h.g->inputs.out_channels.value = 4;
      // 2 ms of fade, and the tick it starts in
      h.run(0.004);
      REQUIRE(int(h.g->outputs.audio.channels) == 4);
      // Every grain with a part past output 3 faded out: none plays on
      // unheard there; the others play on where they were
      for(auto& g : grains)
        if(g.m_active)
          CHECK(!reaches(g.m_pan, 4));
      for(auto& [i, pan] : staying)
      {
        CAPTURE(i);
        CHECK(grains[i].m_active);
        CHECK(grains[i].m_pan.a == pan.a);
        CHECK(grains[i].m_pan.at_a == pan.at_a);
        CHECK(grains[i].m_pan.at_b == pan.at_b);
      }
      h.run(0.1);

      // No step in the outputs that stay: a cut grain would leave one of at
      // least 0.3, the bells and fades a few hundredths at most
      for(int c = 0; c < 4; c++)
      {
        CAPTURE(c);
        double most = 0.;
        long most_at = 0;
        for(long s = change - 64; s < (long)h.rec[c].size(); s++)
          if(const double d = std::abs(h.rec[c][s] - h.rec[c][s - 1]); d > most)
          {
            most = d;
            most_at = s - change;
          }
        CAPTURE(most_at);
        CHECK(most < 0.1);
      }
    }
}

TEST_CASE("Output Channels more while it plays: the grains of the tick they are asked in go among all of them, whole", "[output][channel-mode]")
{
  for(auto mode : {channel_mode::Circular, channel_mode::PerFile})
  {
    CAPTURE(int(mode));
    Host h{1., 1, 1.f};
    // Files of a second, as long as the Sound file: grains as long in both
    Folder f{8, rate};
    if(mode == channel_mode::PerFile)
      h.use(f, order::Alphabetical);
    place_grains(h, mode, 2.f, 2);
    // Grains of 240 samples, one every 60: one in every tick at least
    h.g->inputs.dur.value = 0.005f;
    h.g->inputs.density.value = 4.f;
    h.run(0.1);
    REQUIRE(int(h.g->outputs.audio.channels) == 2);
    REQUIRE(!h.started.empty());
    const int last = output_of(h.started.back().pan);
    h.forget();

    h.g->inputs.out_channels.value = 8;
    h.tick();
    REQUIRE(int(h.g->outputs.audio.channels) == 8);
    // A grain made in that tick
    REQUIRE(!h.started.empty());
    // Nothing in the outputs asked for in the tick they are asked in: the
    // host makes their buffers for the next one
    for(int c = 2; c < 8; c++)
      for(double x : h.rec[c])
        REQUIRE(x == 0.);
    h.run(0.3);

    // In the order they started; those starting on the same sample in any
    // order among them
    auto started = h.started;
    std::ranges::stable_sort(started, {}, &Started::at);
    std::set<int> seen;
    int prev = last;
    for(std::size_t k = 0; k < started.size();)
    {
      CAPTURE(k);
      std::size_t end = k;
      std::multiset<int> outs, expected;
      for(; end < started.size() && started[end].at == started[k].at; end++)
      {
        const auto& s = started[end];
        const int o = output_of(s.pan);
        outs.insert(o);
        seen.insert(o);
        if(mode == channel_mode::Circular)
          expected.insert((prev + 1 + int(end - k)) % 8);
        else
          expected.insert(s.file % 8);
      }
      CHECK(outs == expected);
      if(mode == channel_mode::Circular)
        prev = outs == expected ? (prev + int(end - k)) % 8 : output_of(started[end - 1].pan);
      k = end;
    }
    CHECK(seen == std::set{0, 1, 2, 3, 4, 5, 6, 7});
    // Each heard whole in its output, from its start: a run of 240 samples
    for(int c = 0; c < 8; c++)
    {
      CAPTURE(c);
      const auto r = h.runs(c);
      CHECK(r.size() > 5);
      for(auto& run : r)
        CHECK(std::abs(long(run.size()) - 240) <= 1);
    }
  }
  // A host that does not give them: a grain placed in them waits a tick,
  // then goes among the outputs there are, whole
  {
    Host h{1., 1, 1.f};
    // Every grain in the output of file 5: the sixth asked for, else the
    // second
    Folder f{8, rate};
    h.use(f, order::Single, "5");
    place_grains(h, channel_mode::PerFile, 2.f, 2);
    // One every 480 samples: apart
    h.g->inputs.dur.value = 0.005f;
    h.g->inputs.density.value = 0.5f;
    h.run(0.1);
    h.g->outputs.audio.request_channels = [](int) { };
    h.g->inputs.out_channels.value = 8;
    h.forget();
    // A grain made in the tick they are asked in
    h.trigger();
    h.tick();
    REQUIRE(std::ranges::any_of(h.g->grains, &Granola::Grain::m_waits));
    h.run(0.3);
    REQUIRE(int(h.g->outputs.audio.channels) == 2);
    REQUIRE(h.started.size() > 20);
    for(auto& g : h.g->grains)
    {
      CHECK(!g.m_waits);
      if(g.m_active)
        CHECK(output_of(g.m_pan) == 1);
    }
    // Every grain heard, whole, but those cut by the start or the end of
    // what is kept
    const auto runs = h.runs(1);
    CHECK(h.runs(0).empty());
    for(auto& run : runs)
      CHECK(std::abs(long(run.size()) - 240) <= 1);
    CHECK(runs.size() + 2 >= h.started.size());
  }
}

TEST_CASE("Channel Mode Per file: a grain in the output of its file's index, around again past the last", "[output][channel-mode][folder]")
{
  for(int outs : {3, 5, 8})
  {
    CAPTURE(outs);
    Host h{1., 1, 1.f};
    Folder f{5};
    h.use(f, order::Random);
    place_grains(h, channel_mode::PerFile, 2.f, outs);
    h.run(2.);
    REQUIRE(h.started.size() > 50);
    std::set<int> files;
    for(auto& s : h.started)
    {
      CAPTURE(s.file);
      REQUIRE(s.file >= 0);
      files.insert(s.file);
      CHECK(output_of(s.pan) == s.file % outs);
      CHECK(s.pan.all == 0.f);
    }
    CHECK(files.size() == 5);
  }
  // Spread 1: in its file's output alone too; 0.5: half there, half in all
  for(float spread : {1.f, 0.5f})
  {
    CAPTURE(spread);
    Host h{1., 1, 1.f};
    Folder f{4};
    h.use(f, order::Alphabetical);
    place_grains(h, channel_mode::PerFile, spread, 4);
    h.run(1.);
    REQUIRE(h.started.size() > 20);
    for(auto& s : h.started)
    {
      CHECK(output_of(s.pan) == s.file);
      CHECK(s.pan.all == Catch::Approx(1.f - std::min(spread, 1.f)));
    }
  }
}

TEST_CASE("Channel Mode Per file: one file, the picked one or the Sound file, in one output", "[output][channel-mode][folder]")
{
  {
    // The Sound file is the first file: the first output
    Host h{1., 2, 1.f};
    place_grains(h, channel_mode::PerFile, 2.f, 4);
    h.run(1.);
    REQUIRE(h.started.size() > 20);
    for(auto& s : h.started)
      CHECK(output_of(s.pan) == 0);
  }
  {
    // Single file: the picked file's output, another when another is picked
    Host h{1., 1, 1.f};
    Folder f{6};
    h.use(f, order::Single, "4");
    place_grains(h, channel_mode::PerFile, 2.f, 4);
    h.run(1.);
    REQUIRE(h.started.size() > 20);
    for(auto& s : h.started)
    {
      CHECK(s.file == 4);
      CHECK(output_of(s.pan) == 0);
    }
    h.g->inputs.sound_file.value = "2";
    const std::size_t from = h.started.size();
    h.run(1.);
    REQUIRE(h.started.size() > from + 20);
    for(std::size_t k = from + 1; k < h.started.size(); k++)
    {
      CHECK(h.started[k].file == 2);
      CHECK(output_of(h.started[k].pan) == 2);
    }
  }
}

TEST_CASE("Channel Mode from execution: a mode out of the list places grains at random", "[output][channel-mode]")
{
  Host h{1., 1, 1.f};
  place_grains(h, channel_mode(3), 2.f, 4);
  h.run(2.);
  REQUIRE(h.started.size() > 50);
  std::set<int> outs;
  for(auto& s : h.started)
    outs.insert(output_of(s.pan));
  CHECK(outs == std::set{0, 1, 2, 3});
  // Changed while it plays: Circular from the next grain on
  h.g->inputs.channel_mode.value = channel_mode::Circular;
  const std::size_t from = h.started.size();
  h.run(1.);
  REQUIRE(h.started.size() > from + 20);
  for(std::size_t k = from + 1; k < h.started.size(); k++)
    CHECK(output_of(h.started[k].pan) == (output_of(h.started[k - 1].pan) + 1) % 4);
}

TEST_CASE("Outputs, Source Channels, Channel Offset: which channels of the sound reach which outputs", "[grain][output]")
{
  struct expect
  {
    int src, offset, outs;
    std::vector<int> tags; // of each output
  };
  for(auto c : std::vector<expect>{
          {0, 0, 0, {20, 21, 22}},
          {1, 2, 0, {22}},
          {2, 1, 0, {21, 22}},
          {2, 1, 5, {21, 22, 21, 22, 21}},
          {3, 2, 0, {20, 21, 22}}})
  {
    CAPTURE(c.src, c.offset, c.outs);
    Host h{1., 3};
    h.g->inputs.src_channels.value = c.src;
    h.g->inputs.channel_offset.value = c.offset;
    h.g->inputs.out_channels.value = c.outs;
    h.run(0.1);
    h.forget();
    h.run(0.5);
    REQUIRE((int)h.g->outputs.audio.channels == (int)c.tags.size());
    for(std::size_t j = 0; j < c.tags.size(); j++)
    {
      CAPTURE(j);
      const auto segs = h.segments(int(j));
      REQUIRE(!segs.empty());
      for(auto& s : segs)
        CHECK(s.tag == c.tags[j]);
    }
  }
}

// ---------------------------------------------------------------- Defaults and ports

TEST_CASE("A new Granola: two outputs, each grain panned between them", "[output][defaults]")
{
  const G fresh;
  REQUIRE(fresh.inputs.out_channels.value == 2);
  REQUIRE(fresh.inputs.spread.value == 1.f);
  // A mono sound with those defaults
  Host h{1., 1, 1.f};
  h.g->inputs.out_channels.value = fresh.inputs.out_channels.value;
  h.g->inputs.spread.value = fresh.inputs.spread.value;
  h.g->inputs.dur.value = 0.005f;
  h.run(0.01);
  h.forget();
  h.run(3.);
  REQUIRE((int)h.g->outputs.audio.channels == 2);
  std::vector<double> balance;
  for(auto& s : h.started)
  {
    const long mid = s.at + 100 - h.rec_from;
    if(mid >= (long)h.rec[0].size())
      continue;
    const double l = h.rec[0][mid], r = h.rec[1][mid];
    // As loud wherever it is
    CHECK(l * l + r * r == Catch::Approx(1.).margin(1e-4));
    balance.push_back(r * r);
  }
  REQUIRE(balance.size() > 100);
  // Anywhere between the two, as often on either side
  CHECK(*std::ranges::min_element(balance) < 0.1);
  CHECK(*std::ranges::max_element(balance) > 0.9);
  CHECK(mean(balance) == Catch::Approx(0.5).margin(0.08));
}

TEST_CASE("Every port says what it does", "[ports]")
{
  int inputs = 0, outputs = 0;
  G g;
  avnd::input_introspection<G>::for_all(g.inputs, [&]<typename F>(F&) {
    CAPTURE(std::string(avnd::get_name<F>()));
    CHECK(avnd::has_description<F>);
    if constexpr(avnd::has_description<F>)
    {
      constexpr std::string_view d = avnd::get_description<F>();
      CHECK(d.size() > 20);
      CHECK(d.ends_with('.'));
      CHECK(std::ranges::all_of(d, [](char c) { return c >= 32 && c < 127; }));
    }
    inputs++;
  });
  avnd::output_introspection<G>::for_all(g.outputs, [&]<typename F>(F&) {
    CAPTURE(std::string(avnd::get_name<F>()));
    CHECK(avnd::has_description<F>);
    outputs++;
  });
  CHECK(inputs == 44);
  CHECK(outputs == 2);
}

// ---------------------------------------------------------------- Duration Mode

namespace
{
//! Grains read in Time mode for \p seconds of Duration Time
void time_mode(Host& h, float seconds)
{
  h.g->inputs.dur_mode.value = duration_mode::Time;
  h.g->inputs.dur_time.value = seconds;
}
}

TEST_CASE("Duration Mode Time: grains last Duration Time whatever the length of the sound; Region a part of it", "[duration-mode]")
{
  for(double sound : {1., 10.})
    for(bool timed : {false, true})
    {
      CAPTURE(sound, timed);
      Host h{sound};
      h.g->inputs.dur.value = 0.05f;
      if(timed)
        time_mode(h, 0.05f);
      const auto segs = heard(h, 3. * sound, 0.);
      REQUIRE(segs.size() >= 3);
      const double want = timed ? 0.05 * rate : 0.05 * sound * rate;
      for(auto& s : segs)
        CHECK(s.length == Catch::Approx(want).margin(2));
    }
}

TEST_CASE("Duration Mode Time: a grain every Duration Time at Density 1, at any pitch with Keep time", "[duration-mode][timing]")
{
  for(float pitch : {1.f, 2.f})
  {
    CAPTURE(pitch);
    Host h{4.};
    auto& in = h.g->inputs;
    time_mode(h, 0.05f);
    in.keep_time.value = true;
    in.rate.value = pitch;
    in.density.value = 1.f;
    h.run(0.5);
    REQUIRE(h.started.size() > 8);
    for(std::size_t k = 1; k < h.started.size(); k++)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(0.05 * rate).margin(1));
  }
}

TEST_CASE("Duration Mode Time: a region shorter than the grain ends it there, or with Wrap at end once around; the pace stays", "[duration-mode][region]")
{
  for(bool wrap : {false, true})
  {
    CAPTURE(wrap);
    Host h;
    auto& in = h.g->inputs;
    // A region of 0.1 s, the grain starting half way in it
    in.sample_start.value = 0.2f;
    in.sample_end.value = 0.3f;
    in.pos.value = 0.5f;
    in.loopmode.value = wrap;
    time_mode(h, 0.25f);
    in.density.value = 1.f;
    h.forget();
    h.run(1.6);
    const auto runs = h.runs();
    REQUIRE(runs.size() >= 4);
    for(auto& r : runs)
      CHECK(double(r.size()) == Catch::Approx(wrap ? 0.1 * rate : 0.05 * rate).margin(2));
    REQUIRE(h.started.size() >= 5);
    for(std::size_t k = 1; k < h.started.size(); k++)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(0.25 * rate).margin(1));
  }
}

TEST_CASE("Duration Mode Time: Scan Straight stops where a grain of Duration Time still fits", "[duration-mode][scan]")
{
  for(bool timed : {false, true})
  {
    CAPTURE(timed);
    Host h;
    auto& in = h.g->inputs;
    in.scan.value = 1.f;
    in.scan_mode.value = scan_mode::Straight;
    // Duration's 0.05 would stop at 0.95, Duration Time's 0.2 s at 0.8
    time_mode(h, 0.2f);
    if(!timed)
      in.dur_mode.value = duration_mode::Region;
    in.density.value = 0.25f;
    h.run(1.5);
    h.forget();
    h.run(1.);
    const auto segs = h.segments();
    REQUIRE(!segs.empty());
    for(auto& s : segs)
      CHECK(s.rel == Catch::Approx(timed ? 0.8 : 0.95).margin(0.002));
  }
}

TEST_CASE("Duration Deviation in Time mode: lengths 2^N(0, d / 2) times Duration Time, as many shorter as longer", "[duration-mode][grain]")
{
  for(float dev : {0.4f, 1.f})
  {
    CAPTURE(dev);
    Host h{0.5};
    auto& in = h.g->inputs;
    time_mode(h, 0.01f);
    in.dur_j.value = dev;
    // A grain every 0.2 s: the longest, 16 times Duration Time, ends before
    // the next one
    in.density.value = 0.05f;
    in.loopmode.value = true;
    in.pos.value = 0.f;
    const auto segs = heard(h, 80., 0.);
    REQUIRE(segs.size() > 300);
    std::vector<double> oct;
    for(auto& s : segs)
      oct.push_back(std::log2(double(s.length) / (0.01 * rate)));
    CHECK(mean(oct) == Catch::Approx(0.).margin(0.07));
    CHECK(stddev(oct) == Catch::Approx(dev / 2.).epsilon(0.12));
    for(double o : oct)
      CHECK(std::abs(o) <= 4. + 1e-2);
  }
}

TEST_CASE("Duration Mode Time with a folder: the grains of every file last the same time", "[duration-mode][folder]")
{
  for(bool timed : {false, true})
  {
    CAPTURE(timed);
    Host h;
    Folder f{0};
    f.add("a.wav", 1, rate / 10, 0);
    f.add("b.wav", 2, rate / 2, 1);
    f.add("c.wav", 3, rate, 2);
    h.use(f, order::Alphabetical);
    auto& in = h.g->inputs;
    in.dur.value = 0.05f;
    time_mode(h, 0.02f);
    if(!timed)
      in.dur_mode.value = duration_mode::Region;
    in.density.value = 0.1f;
    const auto segs = heard(h, 3., 0.);
    REQUIRE(segs.size() >= 9);
    REQUIRE(file_set(segs) == std::set<int>{0, 1, 2});
    for(auto& s : segs)
    {
      CAPTURE(s.tag);
      const double frames = std::array{rate / 10, rate / 2, rate}[s.tag - 1];
      CHECK(s.length == Catch::Approx(timed ? 0.02 * rate : 0.05 * frames).margin(2));
    }
  }
}

TEST_CASE("Duration Mode: switching it plays the other control, and writes neither", "[duration-mode]")
{
  Host h;
  auto& in = h.g->inputs;
  in.dur.value = 0.05f;
  in.dur_time.value = 0.02f;
  for(auto m : {duration_mode::Time, duration_mode::Region, duration_mode::Time})
  {
    CAPTURE(int(m));
    in.dur_mode.value = m;
    const auto segs = heard(h, 0.5, 0.1);
    REQUIRE(segs.size() >= 2);
    for(auto& s : segs)
      CHECK(s.length == Catch::Approx(m == duration_mode::Time ? 0.02 * rate : 0.05 * rate).margin(2));
    CHECK(in.dur.value == 0.05f);
    CHECK(in.dur_time.value == 0.02f);
  }
}

// ---------------------------------------------------------------- Quantize

namespace
{
//! Where the points of a grid of \p quarters quarter notes fall, in samples,
//! at \p tempo from the start
double grid_step(double quarters, double tempo)
{
  return quarters * 60. / tempo * rate;
}
//! How far \p at is from the nearest point of a grid of \p step samples
double off_grid(long at, double step)
{
  const double k = std::round(at / step);
  return std::abs(at - k * step);
}
}

TEST_CASE("Quantize: grains start on the grid's points, at any tempo", "[quantize][timing]")
{
  for(auto mode : {quantize_mode::Subdivide, quantize_mode::Skip})
  for(double tempo : {120., 90.})
  {
    CAPTURE(int(mode), tempo);
    Host h;
    h.tempo = tempo;
    auto& in = h.g->inputs;
    in.quantize.value = halp::grid_value::note(1. / 8.);
    in.quantize_mode.value = mode;
    if(mode == quantize_mode::Subdivide)
    {
      // A grain of 0.3 s: about an eighth at 120 and 90 BPM, one a point
      time_mode(h, 0.3f);
      in.keep_time.value = true;
    }
    // Skip: a grain of 0.05 s, more often than the grid, still one a point
    in.density.value = 1.f;
    h.run(3.);
    const double step = grid_step(0.5, tempo);
    REQUIRE(h.started.size() >= 8);
    for(std::size_t k = 0; k < h.started.size(); k++)
    {
      CAPTURE(k, h.started[k].at);
      CHECK(off_grid(h.started[k].at, step) <= 1.);
      // One a point: at most as often as the grid
      if(k > 0)
        CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(step).margin(1.));
    }
  }
}

TEST_CASE("Quantize: Density sets how many points between grains, the nearest whole number", "[quantize][timing]")
{
  // A grain of a sixteenth, a grid of sixteenths. Skip: a grain a point at
  // most, at any Density; Subdivide: more a step past Density 1.5
  for(auto mode : {quantize_mode::Subdivide, quantize_mode::Skip})
  for(auto [density, points] : std::vector<std::pair<float, int>>{
          {1.f, 1}, {0.5f, 2}, {0.34f, 3}, {0.26f, 4}, {0.7f, 1}, {4.f, 1}})
  {
    if(mode == quantize_mode::Subdivide && density > 1.f)
      continue;
    CAPTURE(int(mode), density);
    Host h{2.};
    h.tempo = 120.;
    auto& in = h.g->inputs;
    in.quantize.value = halp::grid_value::note(1. / 16.);
    in.quantize_mode.value = mode;
    time_mode(h, 0.125f);
    in.keep_time.value = true;
    in.density.value = density;
    h.run(4.);
    const double step = grid_step(0.25, 120.);
    REQUIRE(h.started.size() >= 6);
    for(std::size_t k = 1; k < h.started.size(); k++)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(points * step).margin(1.));
  }
}

TEST_CASE("Quantize: a Trigger and the notes of a chord wait for the next point", "[quantize][midi]")
{
  const double step = grid_step(1., 120.); // quarters
  {
    Host h;
    h.tempo = 120.;
    h.g->inputs.quantize.value = halp::grid_value::note(1. / 4.);
    h.g->inputs.quantize_mode.value = quantize_mode::Skip;
    h.continuous(false);
    h.run(0.3); // 14400: the next quarter at 24000
    REQUIRE(h.started.empty());
    h.trigger();
    h.run(0.4);
    REQUIRE(h.started.size() == 1);
    CHECK(h.started[0].at == Catch::Approx(step).margin(1.));
  }
  {
    Host h;
    h.tempo = 120.;
    auto& in = h.g->inputs;
    in.quantize.value = halp::grid_value::note(1. / 4.);
    in.quantize_mode.value = quantize_mode::Skip;
    in.on_midi.value = on_midi::Trigger;
    in.density.value = 0.01f; // one grain a note, here
    h.continuous(false);
    h.run(0.3);
    h.press(60);
    h.press(64);
    h.press(67);
    h.run(0.4);
    REQUIRE(h.started.size() == 3);
    std::vector<long> at;
    for(auto& s : h.started)
      at.push_back(s.at);
    std::ranges::sort(at);
    // From the point on, one a sample
    CHECK(at[0] == Catch::Approx(step).margin(1.));
    CHECK(at[2] - at[0] <= 2);
  }
}

namespace
{
//! The grains of \p starts in each whole step of a grid of \p step samples
//! from its point at \p from on, up to \p to: \p count of them a step, the
//! first on the point, the others evenly between it and the next one
void evenly_in_steps(const std::vector<long>& starts, double from, double to, double step, int count)
{
  int steps = 0;
  for(double p0 = from; p0 + step <= to; p0 += step, steps++)
  {
    std::vector<long> in;
    for(long at : starts)
      if(at >= p0 - 1. && at < p0 + step - 1.)
        in.push_back(at);
    CAPTURE(p0, step, count);
    REQUIRE(in.size() == (std::size_t)count);
    for(int i = 0; i < count; i++)
    {
      CAPTURE(i, in[i]);
      CHECK(double(in[i]) == Catch::Approx(p0 + step * i / count).margin(1.));
    }
  }
  CHECK(steps >= 3);
}
std::vector<long> starts_of(const Host& h)
{
  std::vector<long> at;
  for(auto& s : h.started)
    at.push_back(s.at);
  std::ranges::sort(at);
  return at;
}
}

TEST_CASE("Quantize: a Density of more grains than points plays them evenly in each step, from its point", "[quantize][timing]")
{
  // An eighth of 12000 samples at 120 BPM, a grain of 11520 at Density 1:
  // Density 1, 2, 3, 4 are 1.04, 2.08, 3.1, 4.2 grains a step
  const double step = grid_step(0.5, 120.);
  for(int block : {64, 37, 7})
    for(int density : {1, 2, 3, 4})
    {
      CAPTURE(block, density);
      Host h{2.};
      h.block = block;
      h.tempo = 120.;
      auto& in = h.g->inputs;
      in.quantize.value = halp::grid_value::note(1. / 8.);
      in.quantize_mode.value = quantize_mode::Subdivide;
      time_mode(h, 0.24f);
      in.keep_time.value = true;
      in.density.value = float(density);
      h.run(1.5);
      evenly_in_steps(starts_of(h), 0., double(h.now), step, density);
    }
  // Not powers of two: a step of 5 at Density 5
  {
    Host h{2.};
    h.tempo = 120.;
    auto& in = h.g->inputs;
    in.quantize.value = halp::grid_value::note(1. / 8.);
    in.quantize_mode.value = quantize_mode::Subdivide;
    time_mode(h, 0.24f);
    in.keep_time.value = true;
    in.density.value = 4.8f;
    h.run(1.5);
    evenly_in_steps(starts_of(h), 0., double(h.now), step, 5);
  }
}

TEST_CASE("Quantize: a held note plays its grains evenly in each step as well", "[quantize][midi]")
{
  const double step = grid_step(0.5, 120.);
  for(int block : {64, 37})
    for(int density : {1, 2, 3, 4})
    {
      CAPTURE(block, density);
      Host h{2.};
      h.block = block;
      h.tempo = 120.;
      auto& in = h.g->inputs;
      in.quantize.value = halp::grid_value::note(1. / 8.);
      in.quantize_mode.value = quantize_mode::Subdivide;
      in.on_midi.value = on_midi::Trigger;
      time_mode(h, 0.24f);
      in.keep_time.value = true;
      in.density.value = float(density);
      h.continuous(false);
      h.run(0.3); // 14400: its first grain at the eighth of 24000
      REQUIRE(h.started.empty());
      h.press(60);
      h.run(1.5);
      evenly_in_steps(starts_of(h), 2. * step, double(h.now), step, density);
    }
}

TEST_CASE("Quantize: Density changed within a step plays its count from the next point; 0 none", "[quantize][timing]")
{
  const double step = grid_step(0.5, 120.); // 12000
  Host h{2.};
  h.block = 50;
  h.tempo = 120.;
  auto& in = h.g->inputs;
  in.quantize.value = halp::grid_value::note(1. / 8.);
  in.quantize_mode.value = quantize_mode::Subdivide;
  time_mode(h, 0.24f);
  in.keep_time.value = true;
  in.density.value = 2.f;
  h.run(1.); // 48000: four steps of 2
  // 3 from sample 30 of the tick at 48000, inside the step of 48000
  in.density.value = 3.f;
  in.density.values[30] = 3.f;
  h.run(1.);
  const auto at = starts_of(h);
  evenly_in_steps(at, 0., 48000., step, 2);
  evenly_in_steps(at, 60000., 96000., step, 3);
  // The grain at the point of 48000 came before the change; the other one
  // of that step at Density 2's place
  CHECK(std::ranges::count_if(at, [](long a) { return a >= 47999 && a < 59999; }) == 2);
  // Density 0 within a step: none of its other grains. The step of 96000
  // has its grains at 96000, 100000 and 104000.
  h.run(0.1); // to 100800
  CHECK(h.started.size() == at.size() + 2);
  in.density.value = 0.f;
  in.density.values[30] = 0.f;
  const auto before = h.started.size();
  h.run(0.5);
  CHECK(h.started.size() == before);
}

TEST_CASE("Quantize: the grains of a step follow the tempo", "[quantize][timing]")
{
  Host h{2.};
  h.block = 37;
  h.tempo = 120.;
  auto& in = h.g->inputs;
  in.quantize.value = halp::grid_value::note(1. / 8.);
  in.quantize_mode.value = quantize_mode::Subdivide;
  time_mode(h, 0.24f); // 11520 samples
  in.keep_time.value = true;
  in.density.value = 2.f;
  h.run(1.);
  const long change = h.now;
  // 90 BPM: an eighth of 16000, 2.78 grains of 5760: 3 a step
  h.tempo = 90.;
  h.run(2.);
  const auto at = starts_of(h);
  std::vector<long> before, after;
  for(long a : at)
    (a < change ? before : after).push_back(a);
  REQUIRE(before.size() >= 6);
  for(std::size_t k = 1; k < before.size(); k++)
    CHECK(before[k] - before[k - 1] == Catch::Approx(6000.).margin(1.));
  // From the first point at 90 on
  std::vector<long> late;
  for(long a : after)
    if(a >= change + 16000)
      late.push_back(a);
  REQUIRE(late.size() >= 9);
  for(std::size_t k = 1; k < late.size(); k++)
    CHECK(late[k] - late[k - 1] == Catch::Approx(16000. / 3.).margin(1.5));
}

TEST_CASE("Quantize in seconds: points every that many seconds since playback started", "[quantize][timing]")
{
  Host h;
  h.tempo = 140.;
  h.g->inputs.quantize.value = halp::grid_value::seconds(0.1);
  h.g->inputs.quantize_mode.value = quantize_mode::Skip;
  h.g->inputs.density.value = 0.5f; // a grain of 0.05 s every 0.1 s
  h.run(2.);
  REQUIRE(h.started.size() >= 10);
  for(std::size_t k = 0; k < h.started.size(); k++)
  {
    CAPTURE(k);
    CHECK(off_grid(h.started[k].at, 0.1 * rate) <= 1.);
    if(k > 0)
      CHECK(h.started[k].at - h.started[k - 1].at == Catch::Approx(0.1 * rate).margin(1.));
  }
}

TEST_CASE("Quantize to notes while the transport stands still: no grain, as there is no point", "[quantize]")
{
  Host h; // tempo 0 here: ticks with no musical position
  h.g->inputs.quantize.value = halp::grid_value::note(1. / 8.);
  h.run(1.);
  CHECK(h.started.empty());
  // None again: grains at once
  h.g->inputs.quantize.value = {};
  h.run(0.2);
  CHECK(!h.started.empty());
}

// ---------------------------------------------------------------- Quantize Mode

namespace
{
//! What a Quantize Mode makes of a step of the grid: a grain every \p period
//! steps, \p count of them in that step, \p spread through it from its point
//! (else all on the point)
struct step_pattern
{
  int period{1};
  int count{1};
  bool spread{};
};

//! The steps of a grid of \p step samples from 0 to \p to, each with the
//! grains of \p starts in it, a sample before its point included
std::vector<std::vector<long>> by_step(const std::vector<long>& starts, double step, double to)
{
  std::vector<std::vector<long>> steps;
  for(double p0 = 0.; p0 + step <= to; p0 += step)
  {
    auto& in = steps.emplace_back();
    for(long at : starts)
      if(at >= p0 - 1. && at < p0 + step - 1.)
        in.push_back(at);
  }
  return steps;
}

//! The grains of \p starts as \p pat says, on a grid of \p step samples,
//! from the first step with a grain on. The first of a step on its point,
//! as the grid finds it (a sample early when the transport's quarter notes
//! round down); the others at their own sample from it
void follows(const std::vector<long>& starts, double step, double to, step_pattern pat)
{
  const auto steps = by_step(starts, step, to);
  std::size_t first = 0;
  while(first < steps.size() && steps[first].empty())
    first++;
  REQUIRE(first < steps.size());
  int checked = 0;
  for(std::size_t j = first; j < steps.size(); j++)
  {
    CAPTURE(j, pat.period, pat.count, pat.spread);
    const auto& in = steps[j];
    if((j - first) % pat.period != 0)
    {
      CHECK(in.empty());
      continue;
    }
    REQUIRE(in.size() == (std::size_t)pat.count);
    const long p0 = in[0];
    CHECK(off_grid(p0, step) <= 1.);
    for(int i = 0; i < pat.count; i++)
    {
      CAPTURE(i);
      const long want = pat.spread ? std::lround(double(p0) + step * i / pat.count) : p0;
      CHECK(in[i] == want);
    }
    checked++;
  }
  CHECK(checked >= 3);
}

//! A Host of Continuous on a grid of eighths at 120 BPM, 12000 samples, in
//! Quantize Mode \p mode, grains of \p seconds at \p density
void eighths(Host& h, quantize_mode mode, float seconds, float density)
{
  h.tempo = 120.;
  auto& in = h.g->inputs;
  in.quantize.value = halp::grid_value::note(1. / 8.);
  in.quantize_mode.value = mode;
  time_mode(h, seconds);
  in.keep_time.value = true;
  in.density.value = density;
}
}

TEST_CASE("Quantize Mode: Chord at first", "[quantize][quantize-mode]")
{
  G g;
  CHECK(g.inputs.quantize_mode.value == quantize_mode::Chord);
}

TEST_CASE("Quantize Mode: what each mode plays a step, at Density 0.5, 1, 2, 3, short and long grains", "[quantize][quantize-mode][timing]")
{
  constexpr double step = 12000.;
  // Grains of 3360 and 21600 samples: at Density 1 about 3.6 a step, and
  // one every 1.8 steps
  struct expect
  {
    quantize_mode mode;
    float seconds, density;
    step_pattern pat;
  };
  const std::vector<expect> cases{
      // Skip: a grain every round(interval / step) points, one at least
      {quantize_mode::Skip, 0.07f, 0.5f, {1, 1}},
      {quantize_mode::Skip, 0.07f, 1.f, {1, 1}},
      {quantize_mode::Skip, 0.07f, 2.f, {1, 1}},
      {quantize_mode::Skip, 0.07f, 3.f, {1, 1}},
      {quantize_mode::Skip, 0.45f, 0.5f, {4, 1}},
      {quantize_mode::Skip, 0.45f, 1.f, {2, 1}},
      {quantize_mode::Skip, 0.45f, 2.f, {1, 1}},
      {quantize_mode::Skip, 0.45f, 3.f, {1, 1}},
      // Subdivide: round(step / interval) a step, evenly; longer intervals
      // skip points
      {quantize_mode::Subdivide, 0.07f, 0.5f, {1, 2, true}},
      {quantize_mode::Subdivide, 0.07f, 1.f, {1, 4, true}},
      {quantize_mode::Subdivide, 0.07f, 2.f, {1, 7, true}},
      {quantize_mode::Subdivide, 0.07f, 3.f, {1, 11, true}},
      {quantize_mode::Subdivide, 0.45f, 0.5f, {4, 1}},
      {quantize_mode::Subdivide, 0.45f, 1.f, {2, 1}},
      {quantize_mode::Subdivide, 0.45f, 2.f, {1, 1}},
      {quantize_mode::Subdivide, 0.45f, 3.f, {1, 2, true}},
      // Burst: round(Density) a step evenly, whatever the grain; under 1 a
      // grain every round(1 / Density) steps
      {quantize_mode::Burst, 0.07f, 0.5f, {2, 1}},
      {quantize_mode::Burst, 0.07f, 1.f, {1, 1}},
      {quantize_mode::Burst, 0.07f, 2.f, {1, 2, true}},
      {quantize_mode::Burst, 0.07f, 3.f, {1, 3, true}},
      {quantize_mode::Burst, 0.45f, 0.5f, {2, 1}},
      {quantize_mode::Burst, 0.45f, 1.f, {1, 1}},
      {quantize_mode::Burst, 0.45f, 2.f, {1, 2, true}},
      {quantize_mode::Burst, 0.45f, 3.f, {1, 3, true}},
      // Chord: round(Density) on the point itself
      {quantize_mode::Chord, 0.07f, 0.5f, {2, 1}},
      {quantize_mode::Chord, 0.07f, 1.f, {1, 1}},
      {quantize_mode::Chord, 0.07f, 2.f, {1, 2}},
      {quantize_mode::Chord, 0.07f, 3.f, {1, 3}},
      {quantize_mode::Chord, 0.45f, 0.5f, {2, 1}},
      {quantize_mode::Chord, 0.45f, 1.f, {1, 1}},
      {quantize_mode::Chord, 0.45f, 2.f, {1, 2}},
      {quantize_mode::Chord, 0.45f, 3.f, {1, 3}},
  };
  for(int block : {64, 37, 7})
    for(const auto& c : cases)
    {
      CAPTURE(block, int(c.mode), c.seconds, c.density);
      Host h{2.};
      h.block = block;
      eighths(h, c.mode, c.seconds, c.density);
      h.run(3.5);
      follows(starts_of(h), step, double(h.now), c.pat);
    }
}

TEST_CASE("Quantize Mode from execution: a mode out of the list is Chord", "[quantize][quantize-mode]")
{
  for(int m : {4, 7, -1})
  {
    CAPTURE(m);
    Host h{2.};
    eighths(h, quantize_mode(m), 0.07f, 3.f);
    h.run(2.);
    follows(starts_of(h), 12000., double(h.now), {1, 3});
  }
}

TEST_CASE("Quantize Mode Chord: each grain of a chord its own position, pitch and output", "[quantize][quantize-mode]")
{
  Host h{2.};
  h.block = 37;
  eighths(h, quantize_mode::Chord, 0.07f, 3.f);
  auto& in = h.g->inputs;
  in.pos.value = 0.5f;
  in.pos_j.value = 0.5f;
  in.rate_j.value = 0.5f;
  place_grains(h, channel_mode::Circular, 2.f, 5);
  h.run(2.);
  std::map<long, std::vector<const Started*>> chords;
  for(auto& s : h.started)
    chords[s.at].push_back(&s);
  REQUIRE(chords.size() >= 6);
  // Circular: the outputs in turn, a chord on three of them, the next chord
  // from the output after its last
  int turn = -1;
  for(auto& [at, grains] : chords)
  {
    CAPTURE(at);
    CHECK(off_grid(at, 12000.) <= 1.);
    REQUIRE(grains.size() == 3);
    std::set<int> outs;
    for(auto* g : grains)
      outs.insert(output_of(g->pan));
    if(turn < 0)
      for(int t = 0; t < 5; t++)
        if(outs == std::set{t, (t + 1) % 5, (t + 2) % 5})
          turn = t;
    REQUIRE(turn >= 0);
    CHECK(outs == std::set{turn, (turn + 1) % 5, (turn + 2) % 5});
    turn = (turn + 3) % 5;
    // Seen a tick after they started: their speeds known
    if(at + 12000 > h.now)
      continue;
    std::set<double> pos, speed;
    for(auto* g : grains)
    {
      pos.insert(g->pos);
      speed.insert(g->speed);
    }
    CHECK(pos.size() == 3);
    CHECK(speed.size() == 3);
  }
}

namespace
{
// Its random sequence, private: reached as an explicit instantiation may
// name private members
rnd::pcg& rng_of(G& g);
std::normal_distribution<float>& n01_of(G& g);
template <rnd::pcg G::*R, std::normal_distribution<float> G::*N>
struct random_of
{
  friend rnd::pcg& rng_of(G& g) { return g.*R; }
  friend std::normal_distribution<float>& n01_of(G& g) { return g.*N; }
};
template struct random_of<&G::rd, &G::n01>;

//! The same random sequence for every Granola, from \p seed
void seed(G& g, uint64_t seed)
{
  rng_of(g).seed(seed, 0x9E3779B97F4A7C15ull);
  n01_of(g).reset();
}
}

TEST_CASE("Quantize Mode Chord: each grain of a chord its own file of the folder, as Sound Order says", "[quantize][quantize-mode][folder]")
{
  {
    Folder f{5, rate};
    Host h{2.};
    h.block = 37;
    h.use(f, order::Alphabetical);
    eighths(h, quantize_mode::Chord, 0.07f, 3.f);
    h.run(3.);
    std::map<long, std::vector<int>> chords;
    for(auto& s : h.started)
      chords[s.at].push_back(s.file);
    REQUIRE(chords.size() >= 10);
    // In order, around the folder: one a grain, chords included
    std::vector<int> all;
    for(auto& [at, files] : chords)
    {
      CAPTURE(at);
      REQUIRE(files.size() == 3);
      for(int file : files)
        CHECK((file >= 0 && file < 5));
      auto sorted = files;
      // The voices a chord took say nothing of their order: by file, the
      // files of a chord are three in a row of the folder, around
      std::ranges::sort(sorted);
      all.insert(all.end(), sorted.begin(), sorted.end());
      const std::set<int> s(files.begin(), files.end());
      CHECK(s.size() == 3);
    }
    // Every file as often, give or take a chord's worth
    std::map<int, int> count;
    for(int file : all)
      count[file]++;
    REQUIRE(count.size() == 5);
    for(auto& [file, n] : count)
      CHECK(std::abs(n - int(all.size()) / 5) <= 1);
  }
  {
    // Random: each grain any of the five files, whatever the others of its
    // chord. Over 40 sequences, 480 chords and 1440 grains: all three alike
    // once in 25, a file 288 times
    int total = 0, mixed = 0;
    std::map<int, int> count;
    for(uint64_t sequence = 1; sequence <= 40; sequence++)
    {
      CAPTURE(sequence);
      Folder f{5, rate};
      Host h{2.};
      h.block = 37;
      h.use(f, order::Random);
      eighths(h, quantize_mode::Chord, 0.07f, 3.f);
      seed(*h.g, sequence);
      h.run(3.);
      std::map<long, std::vector<int>> chords;
      for(auto& s : h.started)
        chords[s.at].push_back(s.file);
      REQUIRE(chords.size() >= 10);
      for(auto& [at, files] : chords)
      {
        CAPTURE(at);
        REQUIRE(files.size() == 3);
        for(int file : files)
        {
          CHECK((file >= 0 && file < 5));
          count[file]++;
        }
        total++;
        if(std::set(files.begin(), files.end()).size() > 1)
          mixed++;
      }
    }
    CAPTURE(total, mixed);
    CHECK(total - mixed <= total / 10);
    REQUIRE(count.size() == 5);
    for(auto& [file, n] : count)
    {
      CAPTURE(file, n);
      CHECK(std::abs(n - total * 3 / 5) <= total * 3 / 20);
    }
  }
}

TEST_CASE("Quantize Mode Chord: past Max Voices the chord's other grains are left out, never late", "[quantize][quantize-mode][voices]")
{
  // Short grains: two voices, two grains a point of the four asked
  for(int block : {64, 7})
  {
    CAPTURE(block);
    Host h{2.};
    h.block = block;
    eighths(h, quantize_mode::Chord, 0.07f, 4.f);
    h.voices(2);
    h.run(2.);
    follows(starts_of(h), 12000., double(h.now), {1, 2});
  }
  // Grains of a step and a half: the two voices at a point are still busy
  // at the next one, which plays none, nor any later
  {
    Host h{2.};
    h.block = 37;
    eighths(h, quantize_mode::Chord, 0.375f, 4.f);
    h.voices(2);
    h.run(2.);
    follows(starts_of(h), 12000., double(h.now), {2, 2});
  }
}

TEST_CASE("Quantize Mode: a held note plays chords in Chord and bursts in Burst", "[quantize][quantize-mode][midi]")
{
  constexpr double step = 12000.;
  for(auto mode : {quantize_mode::Chord, quantize_mode::Burst})
    for(int block : {64, 37, 7})
    {
      CAPTURE(int(mode), block);
      Host h{2.};
      h.block = block;
      eighths(h, mode, 0.07f, 3.f);
      h.g->inputs.on_midi.value = on_midi::Trigger;
      h.continuous(false);
      h.run(0.3); // 14400: its first grains at the eighth of 24000
      REQUIRE(h.started.empty());
      h.press(60);
      h.run(1.5);
      const auto at = starts_of(h);
      REQUIRE(!at.empty());
      CHECK(at.front() == Catch::Approx(24000).margin(1));
      follows(at, step, double(h.now), {1, 3, mode == quantize_mode::Burst});
    }
  // Two notes held, a chord of each on the same point
  {
    Host h{2.};
    h.block = 37;
    eighths(h, quantize_mode::Chord, 0.07f, 3.f);
    h.g->inputs.on_midi.value = on_midi::TriggerPitch;
    h.continuous(false);
    h.run(0.3);
    h.press(60);
    h.press(67);
    h.run(1.5);
    follows(starts_of(h), step, double(h.now), {1, 6});
  }
}

TEST_CASE("Quantize Mode Chord and Burst: Density Deviation sets the grains of each point", "[quantize][quantize-mode]")
{
  for(auto mode : {quantize_mode::Chord, quantize_mode::Burst})
  {
    CAPTURE(int(mode));
    Host h{2.};
    h.block = 37;
    eighths(h, mode, 0.02f, 4.f);
    h.g->inputs.dens_j.value = 1.f;
    h.run(4.);
    const auto steps = by_step(starts_of(h), 12000., double(h.now));
    std::set<std::size_t> sizes;
    for(std::size_t j = 0; j < steps.size(); j++)
    {
      CAPTURE(j);
      const auto& in = steps[j];
      sizes.insert(in.size());
      // Chord: all on the point; Burst: the first on it, the others evenly
      if(in.empty())
        continue;
      const long p0 = in[0];
      CHECK(off_grid(p0, 12000.) <= 1.);
      for(std::size_t i = 0; i < in.size(); i++)
        CHECK(in[i] == (mode == quantize_mode::Chord ? p0 : std::lround(p0 + 12000. * i / in.size())));
    }
    // Two to eight mostly: more than two sizes in 16 steps
    CHECK(sizes.size() >= 3);
  }
}

TEST_CASE("Prepared again at the same rate, as score does when the outputs change: it plays on as if it was not", "[output][prepare]")
{
  struct setting
  {
    const char* name;
    std::function<void(Host&, Folder&)> set;
  };
  const std::vector<setting> settings{
      {"Shuffle, Circular, the Deviations",
       [](Host& h, Folder& f) {
    h.use(f, order::Shuffle);
    place_grains(h, channel_mode::Circular, 1.5f, 4);
    auto& in = h.g->inputs;
    in.density.value = 6.f;
    in.pos_j.value = 0.2f;
    in.dur_j.value = 0.3f;
    in.rate_j.value = 0.2f;
    in.reverse_chance.value = 0.3f;
    in.gain_j.value = 0.5f;
    in.dens_j.value = 0.5f;
       }},
      {"Random walk, Per file, Scan per file",
       [](Host& h, Folder& f) {
    h.use(f, order::RandomWalk);
    place_grains(h, channel_mode::PerFile, 1.f, 3);
    auto& in = h.g->inputs;
    in.density.value = 6.f;
    in.scan.value = 0.5f;
    in.scan_folder.value = scan_in::PerFile;
    in.dens_j.value = 0.5f;
       }},
      {"Ping-pong, Random, Spread under 1",
       [](Host& h, Folder& f) {
    h.use(f, order::PingPong);
    place_grains(h, channel_mode::Random, 0.7f, 5);
    h.g->inputs.density.value = 6.f;
    h.g->inputs.gain.value = 0.5f;
       }},
      {"Notes held, on an eighth's grid, in bursts",
       [](Host& h, Folder&) {
    place_grains(h, channel_mode::Random, 1.f, 4);
    eighths(h, quantize_mode::Burst, 0.07f, 3.f);
    h.g->inputs.on_midi.value = on_midi::TriggerPitch;
    h.g->inputs.rate_j.value = 0.3f;
    h.press(60);
    h.press(67);
       }},
  };
  for(const auto& [name, set] : settings)
    for(int frames : {512, 1024})
    for(bool more : {false, true})
    {
      CAPTURE(name, frames, more);
      Folder f{7, rate / 4};
      Host a{1., 1, 0.f}, b{1., 1, 0.f};
      set(a, f);
      set(b, f);
      seed(*a.g, 1234);
      seed(*b.g, 1234);
      a.run(0.6);
      b.run(0.6);
      REQUIRE(a.started.size() > 10);
      REQUIRE(a.started.size() == b.started.size());
      const std::size_t from = a.started.size();

      // Two more outputs, then prepared again as the host does in the tick
      // after; or prepared again alone, e.g. for a longer block
      if(more)
        for(Host* h : {&a, &b})
        {
          h->g->inputs.out_channels.value += 2;
          h->tick();
        }
      b.g->prepare({.rate = double(rate), .frames = frames});
      a.run(1.);
      b.run(1.);

      REQUIRE(a.started.size() > from + 20);
      CHECK(a.started.size() == b.started.size());
      // The first grain that differs, if any
      const auto same = [](const Started& x, const Started& y) {
        return x.at == y.at && x.voice == y.voice && x.file == y.file && x.amp == y.amp
               && x.pan.a == y.pan.a && x.pan.at_a == y.pan.at_a && x.pan.at_b == y.pan.at_b
               && x.pan.all == y.pan.all && x.pos == y.pos;
      };
      std::size_t differs = from;
      while(differs < std::min(a.started.size(), b.started.size())
            && same(a.started[differs], b.started[differs]))
        differs++;
      CHECK(differs - from == std::min(a.started.size(), b.started.size()) - from);
      REQUIRE(a.rec.size() == b.rec.size());
      for(std::size_t c = 0; c < a.rec.size(); c++)
      {
        CAPTURE(c);
        const auto [x, y] = std::ranges::mismatch(a.rec[c], b.rec[c]);
        CHECK(x - a.rec[c].begin() == (long)a.rec[c].size());
      }
    }
}
