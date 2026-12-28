if(vStep.val==1)
{
  prints "G91",0
printh 0D
  delay=60
  prints "G1 X-1 F3600",0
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
  prints "G1 X-10 F3600",0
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
  prints "G1 X-50 F3600",0
printh 0D
  delay=60
  prints "G90",0
printh 0D
}
