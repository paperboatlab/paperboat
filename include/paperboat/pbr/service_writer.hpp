#pragma once
// A run written through the pbr service (paperboat's docs/pbr/api.md 2.3), with ResultsWriter's calls: the service makes
// the file, tells who watches it, and keeps the number of an app's kept runs.
//
//   paperboat::pbr::ServiceWriter w(client, {.spool = "simplicial", .name = "motor-step", .keep = 3}, manifest);
//   auto& rows = w.open_table("main", {"t", "x"});
//   rows.append({0.0, 1.0});
//   w.close(paperboat::pbr::Form::folder);
#include <paperboat/pbr/client.hpp>
#include <paperboat/pbr/results.hpp>

#include <chrono>

namespace paperboat::pbr {

// A run's thread does not wait for the service: a table and its rows are sent by a thread of this writer's, in their
// order, and what goes wrong with them is thrown by a later call, close() at the latest. Any other call returns once the
// service has what it says. After an Error, or the service's ServiceError, the service holds the run as far as it got.
// The manifest is this program's: what changed in it is sent with the next table, and by close().
class ServiceWriter : public RunWriter {
 public:
  // Where the run goes: beneath a root (its id, from `POST roots`), or into an app's kept runs. At `path`, or named by
  // `name` and the time (2.3).
  struct Place {
    std::string root = {}, spool = {};  // one of the two
    std::string path = {}, name = {};   // one of the two
    std::string dir = {};               // of a root, where `name` goes: runs/ when not said
    std::size_t keep = 0;               // of a spool: how many runs the app keeps, those of `group` when it says one
    std::optional<std::string> group = {};
    bool automatic = false;  // of a root: a file of every run, of which the service keeps the last
  };

  // `alive`: how often the service hears that this writer is still there, however long its run makes nothing (a write
  // that nobody feeds for 10 minutes is left as a stopped one).
  ServiceWriter(Client service, Place place, Value manifest = {},
                std::chrono::milliseconds alive = std::chrono::minutes(3));
  // Without close() or abort() the run stays as far as it got, a stopped one once the service has not heard of it.
  ~ServiceWriter() override;
  ServiceWriter(const ServiceWriter&) = delete;
  ServiceWriter& operator=(const ServiceWriter&) = delete;

  const std::string& path() const;  // the file's, in its root or its app's kept runs

  Value& manifest() override;
  TableRows& open_table(const std::string& table_id, const std::vector<std::string>& ids) override;
  void table(const std::string& table_id, const std::vector<Column>& columns) override;
  void source(const std::string& path, std::string_view data, const std::string& copied = {},
              const std::string& role = {}) override;
  void add(const std::string& path, std::string_view data, const std::string& type, const std::string& role = {}) override;
  void append(const std::string& path, std::string_view data) override;
  void events(const std::vector<Event>& rows) override;
  void parameters(const std::vector<Parameter>& rows) override;
  void log(const std::vector<LogLine>& rows) override;
  // The form is the service's to choose: a kept run is a folder, any other file a zip; Error for the other one.
  void close(Form form = Form::zip) override;
  void abort() override;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace paperboat::pbr
