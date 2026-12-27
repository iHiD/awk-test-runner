@namespace "interop"

# Sends one call with the line of the program that made it, and returns the reply's value.
# args holds the arguments, each with a tab in front of it.
# It stops the program if the engine replies with an error, or says the scenario is complete.
function exec(name, line, args,    separator, reply, tab) {
  # After the stop, AWK still runs the END rules. A call from one of them ends the program at once.
  if (stopped)
    exit exit_code
  if (!started) {
    started = 1
    exec("program_started", 0)
  }

  printf "%s\t%d%s\n", name, line, args > ENVIRON["INTEROP_CALLS"]
  fflush(ENVIRON["INTEROP_CALLS"])

  # The program may have changed RS, and a reply is always one line.
  separator = RS
  RS = "\n"
  if ((getline reply < ENVIRON["INTEROP_REPLIES"]) <= 0)
    reply = ""
  RS = separator

  tab = index(reply, "\t")
  if (tab) {
    args = substr(reply, tab + 1)
    reply = substr(reply, 1, tab - 1)
  } else {
    args = ""
  }
  if (reply == "done")
    stop(0)
  if (reply != "ok")
    stop(1)
  return args
}

function stop(code) {
  stopped = 1
  exit_code = code
  exit code
}

BEGIN {
  if (!started) {
    started = 1
    exec("program_started", 0)
  }
}
