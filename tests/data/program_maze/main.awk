@include "maze"

BEGIN {
  print "Setting off"
  move()
  turn_left()
  if (can_move())
    move()
  exit 3
}
