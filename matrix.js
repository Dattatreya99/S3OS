//NAME: Matrix JS
function draw() {
  cls(0);
  for (let i = 0; i < 14; i++) {
    let x = i * 11 + 3;
    let y = (t * (2 + i % 3) + i * 17) % 112;
    rect(x, y - 14, 3, 12, 3);
    rect(x, y, 3, 3, 1);
  }
  text(4, 4, "TRANSFERRED!", 5);
}
