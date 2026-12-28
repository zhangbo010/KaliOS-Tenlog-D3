if(tInput.txt!="")
{
  if(numpad.vTarget.val==1)
  {
    prints "TL_SET_TEMP 0 ",0
    prints tInput.txt,0
    printh 0D
  }
  if(numpad.vTarget.val==2)
  {
    prints "TL_SET_TEMP 1 ",0
    prints tInput.txt,0
    printh 0D
  }
  if(numpad.vTarget.val==3)
  {
    prints "TL_SET_TEMP 2 ",0
    prints tInput.txt,0
    printh 0D
  }
  if(numpad.vTarget.val==4)
  {
    prints "TL_SET_FAN ",0
    prints tInput.txt,0
    printh 0D
  }
  if(numpad.vTarget.val==5)
  {
    prints "M92 T0 E",0
    prints tInput.txt,0
    printh 0D
  }
  if(numpad.vTarget.val==6)
  {
    prints "M92 T1 E",0
    prints tInput.txt,0
    printh 0D
  }
}
if(numpad.vBack.val==1)
{
  page main
}
if(numpad.vBack.val==3)
{
  page temp
}
if(numpad.vBack.val==5)
{
  page settings
}
