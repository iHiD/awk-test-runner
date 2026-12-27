# AWK gives a function no way to learn the line it was called from.
# So the test runner's build runs this over main.awk, as
#   gawk -f preprocess.awk main.awk > the file it will run
# Each of a world's functions has a twin that takes the line, such as move_at(line),
# and this rewrites move() on line 7 into move_at(7). Every line keeps its number.

BEGIN {
  folder = ARGV[1]
  if (!sub(/[^\/]*$/, "", folder))
    folder = ""
  while ((getline text < ARGV[1]) > 0)
    if (match(text, /^[ \t]*@include[ \t]+"([^"]+)"/, found))
      read_twins(folder found[1])
  close(ARGV[1])

  # After one of these words a "/" starts a regex, as it does after an operator.
  split("case do else in print printf return", words, " ")
  for (i in words)
    before_regex[words[i]] = 1
}

# Notes the functions in an included file that have a twin.
function read_twins(file,    text, found) {
  if ((getline text < file) < 0) {
    file = file ".awk"
    if ((getline text < file) < 0)
      return
  }
  do {
    if (match(text, /^[ \t]*func(tion)?[ \t]+([A-Za-z_][A-Za-z0-9_]*)_at[ \t]*\(/, found))
      twins[found[2]] = 1
  } while ((getline text < file) > 0)
  close(file)
}

{
  rest = $0
  out = ""
  # operand says whether the last token ended a value, which makes a following "/" a division.
  operand = 0
  word = ""
  while (rest != "") {
    if (match(rest, /^[ \t]+/)) {
      take(RLENGTH)
    } else if (rest ~ /^#/) {
      take(length(rest))
    } else if (match(rest, /^"(\\.|[^"\\])*"?/)) {
      take(RLENGTH)
      operand = 1
    } else if (!operand && match(rest, /^\/(\\.|\[\^?\]?(\\.|[^]\\])*\]|[^\/\\[])*\//)) {
      take(RLENGTH)
      operand = 1
    } else if (match(rest, /^[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)?/)) {
      name = substr(rest, 1, RLENGTH)
      after = substr(rest, RLENGTH + 1)
      if (name in twins && after ~ /^\(/ && word !~ /^func(tion)?$/) {
        out = out name "_at(" NR (after ~ /^\([ \t]*\)/ ? "" : ", ")
        rest = substr(after, 2)
        operand = 0
      } else {
        take(RLENGTH)
        operand = !(name in before_regex)
      }
      word = name
    } else if (match(rest, /^(\+\+|--)/)) {
      take(RLENGTH)
    } else if (match(rest, /^[0-9.][0-9A-Za-z.]*/)) {
      take(RLENGTH)
      operand = 1
    } else {
      operand = rest ~ /^[\])]/
      take(1)
    }
  }
  print out
}

function take(count) {
  out = out substr(rest, 1, count)
  rest = substr(rest, count + 1)
}
