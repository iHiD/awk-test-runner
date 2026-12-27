# Include this file to call the world's functions.
# Each function has a twin that ends in "_at" and takes the line of the call.
# The build writes the twin in place of each call in your code, so every call carries its line.

@include "interop"

# Moves the character one cell forward.
function move() {
  move_at(0)
}

function move_at(__line) {
  interop::exec("move", __line, "")
}

# Turns the character 90 degrees to its left.
function turn_left() {
  turn_left_at(0)
}

function turn_left_at(__line) {
  interop::exec("turn_left", __line, "")
}

# Turns the character 90 degrees to its right.
function turn_right() {
  turn_right_at(0)
}

function turn_right_at(__line) {
  interop::exec("turn_right", __line, "")
}

# Says whether the cell ahead of the character is free.
function can_move() {
  return can_move_at(0)
}

function can_move_at(__line) {
  return interop::exec("can_move", __line, "") == "true"
}

# Says whether the cell to the character's left is free.
function can_turn_left() {
  return can_turn_left_at(0)
}

function can_turn_left_at(__line) {
  return interop::exec("can_turn_left", __line, "") == "true"
}

# Says whether the cell to the character's right is free.
function can_turn_right() {
  return can_turn_right_at(0)
}

function can_turn_right_at(__line) {
  return interop::exec("can_turn_right", __line, "") == "true"
}
