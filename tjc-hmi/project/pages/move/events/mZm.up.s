if(vStep.val==1)
{
  prints "G91",0
printh 0D
  delay=60
  prints "G1 Z-1 F600",0
printh 0D
  delay=60
  prints "G90",0
printh 0D
}
else if(vStep.val==10)
{
  prints "G91",0
printh 0D
  delay=60
  prints "G1 Z-10 F600",0
printh 0D
  delay=60
  prints "G90",0
printh 0D
}
else
{
  prints "G91",0
printh 0D
  delay=60
  prints "G1 Z-50 F600",0
printh 0D
  delay=60
  prints "G90",0
printh 0D
}
